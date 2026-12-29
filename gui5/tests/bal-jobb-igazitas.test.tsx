/**
 * Bal–jobb igazítás: a szabályok (előjel, küszöb, soha nincs erősítés), és a sáv a valódi Eredmény oldalon, valódi tárolókkal. A motort egy
 * kis utánzat adja: a `set_outstage`, a modulkapcsoló és az `apply_measurement` ugyanúgy hat rá, mint a `ws_bridge.hpp`-ben
 * (az alkalmazás mindkét késleltetést felülírja, és teljes állapotot küld vissza), a `get_state`-re pedig a saját állását küldi.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage, LrPolarityLevel, MeasurementResultMessage, ServerMessage } from "@/ws/protocol";

(globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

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

import { compensates, fitsMeasurement, judgeLr, LR_ALIGN_LIMITS, lrOutputs, outputsInRange, pointLr, type LrNumbers } from "@/dsp/lrAlign";
import { PROFILE_CHAIN_CAP } from "@/dsp/profileChain";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { LR_ALIGN_CONFIRM_MS, LR_ALIGN_KEY, useLrAlignStore } from "@/store/lrAlignStore";
import { useSystemStore } from "@/store/systemStore";
import { ROOM_VERIFY_CAP, useToolsStore } from "@/store/toolsStore";
import { ResultPage } from "@/views/measure/ResultPage";
import { forgetAsks } from "@/ws/stateAsks";
import { click, loadI18nAndRo, q, resetMeasure } from "./measureHarness";

const tt = (key: string, vars?: Record<string, string | number>) => translate("hu", key, vars);
const lr = (delayMs: number, levelDb: number, polarityDiffers = false): LrNumbers => ({ delayMs, levelDb, polarityDiffers });
const ZERO = { delayL: 0, delayR: 0, gainL: 0, gainR: 0 };
const BOTH = { delay: true, level: true };

describe("a szabályok", () => {
  it.each([
    [1, 2, { delayL: 1, delayR: 0, gainL: 0, gainR: -2 }],
    [1, -2, { delayL: 1, delayR: 0, gainL: -2, gainR: 0 }],
    [-1, 2, { delayL: 0, delayR: 1, gainL: 0, gainR: -2 }],
    [-1, -2, { delayL: 0, delayR: 1, gainL: -2, gainR: 0 }],
  ])("előjel: %d ms, %d dB – a korábbi késik, a hangosabb halkul", (d, l, want) => {
    const out = lrOutputs(lr(d, l), BOTH, ZERO);
    expect(out).toEqual(want);
    // A beállítás épp a mért különbséget oltja ki, és egyik csatornát sem erősíti
    expect(compensates(out)).toEqual({ delayMs: d, levelDb: l });
    expect(Math.max(out.gainL, out.gainR)).toBeLessThanOrEqual(0);
    expect(Math.min(out.delayL, out.delayR)).toBeGreaterThanOrEqual(0);
    expect(fitsMeasurement(out, lr(d, l))).toBe(true);
    expect(fitsMeasurement(out, lr(-d, l))).toBe(false);
    expect(fitsMeasurement(out, lr(d, -l))).toBe(false);
  });

  it.each([[1, 1], [1, -1], [-1, 1], [-1, -1]])("a közös szint és késleltetés marad: %d ms, %d dB", (d, l) => {
    const out = lrOutputs(lr(d, l), BOTH, { delayL: 8, delayR: 8, gainL: -6, gainR: -6 });
    expect(Math.max(out.gainL, out.gainR)).toBe(-6);
    expect(Math.min(out.gainL, out.gainR)).toBe(-7);
    expect(Math.min(out.delayL, out.delayR)).toBe(8);
    expect(compensates(out)).toEqual({ delayMs: d, levelDb: l });
    // Eltérő kézi szintnél a különbség lecserélődik, de a hangosabb oldal szintje fölé egyik sem mehet
    expect(Math.max(...Object.values(lrOutputs(lr(d, l), { delay: false, level: true }, { delayL: 0, delayR: 0, gainL: -4, gainR: -9 })).slice(2))).toBe(-4);
  });

  it("a motor határán túl nem ajánlható", () => {
    expect(outputsInRange({ delayL: 50, delayR: 49, gainL: -24, gainR: -20 })).toBe(true);
    expect(outputsInRange({ ...ZERO, delayL: 50.1 })).toBe(false);
    expect(outputsInRange({ ...ZERO, gainR: -24.1 })).toBe(false);
  });

  it("a nem kért rész marad", () => {
    expect(lrOutputs(lr(0.3, 0.2), { delay: true, level: false }, { delayL: 0, delayR: 2, gainL: -1, gainR: 0 })).toEqual({
      delayL: 0.3,
      delayR: 0,
      gainL: -1,
      gainR: 0,
    });
  });

  it("küszöbök: alatta nem kérdez, elérve igen, a határ fölött nem ajánl", () => {
    const L = LR_ALIGN_LIMITS;
    const j = (d: number, l: number) => judgeLr(lr(d, l), 40, "none");
    expect(j(L.askDelayMs - 0.01, -(L.askLevelDb - 0.01))).toEqual({ kind: "even" });
    expect(j(-L.askDelayMs, 0)).toEqual({ kind: "ask", delay: true, level: false });
    expect(j(0, L.askLevelDb)).toEqual({ kind: "ask", delay: false, level: true });
    expect(j(L.maxDelayMs, -L.maxLevelDb)).toEqual({ kind: "ask", delay: true, level: true });
    expect(j(L.maxDelayMs + 0.01, 0)).toEqual({ kind: "no", reason: "delay" });
    expect(j(0, -(L.maxLevelDb + 0.01))).toEqual({ kind: "no", reason: "level" });
  });

  it("zaj és polaritás", () => {
    expect(judgeLr(lr(1, 1), LR_ALIGN_LIMITS.minSnrDb - 0.1, "none")).toEqual({ kind: "no", reason: "noise" });
    expect(judgeLr(lr(1, 1), NaN, "none")).toEqual({ kind: "no", reason: "noise" });
    for (const level of ["both", "broadband_only"] as const) expect(judgeLr(lr(1, 1), 40, level)).toEqual({ kind: "no", reason: "wiring" });
    expect(judgeLr(lr(1, 1), 40, "bass_only").kind).toBe("ask");
    // IR nélküli mérésnél a pont saját jelzése dönt
    expect(judgeLr(lr(1, 1, true), 40, null)).toEqual({ kind: "no", reason: "wiring" });
  });

  it("régi motor vagy hiányos mező: nincs szám", () => {
    expect(pointLr({ id: 1, snr_db: 40, peak_db: -10 })).toBeNull();
    expect(pointLr({ id: 1, snr_db: 40, peak_db: -10, lr_delay_ms: 1 })).toBeNull();
    expect(pointLr(undefined)).toBeNull();
  });
});

// ---- a motor utánzata

interface Out {
  delayL: number;
  delayR: number;
  gainL: number;
  gainR: number;
  invertL: number;
  invertR: number;
  dither: number;
  bits: number;
}
let eng: { on: boolean; out: Out };
let taken = 0;
let silent = false;
const push = (m: unknown) => act(() => useDspStore.getState().ingestServerMessage(m as ServerMessage));
const sendState = () =>
  push({
    type: "state",
    reason: "full",
    modules: { outstage: eng.on ? 1 : 0, limiter: 1 },
    outstage: { ...eng.out, delayL: +eng.out.delayL.toFixed(2), delayR: +eng.out.delayR.toFixed(2) },
  });
/** A motor feldolgozza a felület eddigi üzeneteit, sorrendben. */
function engineRuns(): void {
  while (taken < sent.length) {
    const m = sent[taken++] as unknown as Record<string, unknown> & { type: string };
    if (silent) continue;
    if (m.type === "set_outstage") {
      const { type: _type, ...out } = m;
      eng.out = { ...eng.out, ...(out as unknown as Out) };
    }
    else if (m.type === "set_module_outstage") eng.on = Boolean(m.val);
    else if (m.type === "apply_measurement") {
      const d = Number(m.delay_ms ?? 0);
      const ch = m.channel ?? "both";
      if (ch !== "right") eng.out = { ...eng.out, delayL: d, invertL: m.invert ? 1 : 0 };
      if (ch !== "left") eng.out = { ...eng.out, delayR: d, invertR: m.invert ? 1 : 0 };
      act(() => useToolsStore.getState().ingestServerMessage({ type: "measurement_applied", ok: true } as unknown as ServerMessage));
      sendState();
    } else if (m.type === "get_state") sendState();
  }
}
const heard = () => ({ delayL: eng.out.delayL, delayR: eng.out.delayR, gainL: eng.out.gainL, gainR: eng.out.gainR });

const FREQS = [20, 40, 80, 160, 320, 640, 1280, 2560, 5120, 10240, 20000];
const flat = FREQS.map(() => 0);
function result(
  d: number | null,
  l: number,
  over: Partial<MeasurementResultMessage> = {},
  point: Record<string, unknown> = {},
  level: LrPolarityLevel = "none"
): MeasurementResultMessage {
  const mine = d === null ? {} : { lr_delay_ms: d, lr_level_diff_db: l, lr_polarity_differs: false };
  return {
    type: "measurement_result",
    channel: "both",
    snr_db: 42,
    peak_db: -12,
    recommended_preamp_db: -3,
    speaker_low_cutoff_hz: 40,
    point_count: 1,
    points: [{ id: 1, snr_db: 42, peak_db: -12, measured_at: 1000, ...mine, ...point }],
    freqs: FREQS,
    measured_dbs: flat,
    measured_left_dbs: flat,
    measured_right_dbs: flat,
    target_dbs: flat,
    bands: [{ type: 1, freq: 60, gainDb: -4, q: 2 }],
    bands_left: [{ type: 1, freq: 60, gainDb: -4, q: 2 }],
    bands_right: [{ type: 1, freq: 80, gainDb: -3, q: 2 }],
    delay_ms: 0,
    inverted: false,
    recomputed: false,
    lr_bass_j_normal: 0.9,
    lr_bass_j_inverted: 0.1,
    lr_polarity_level: level,
    lr_bass_band_hz: [40, 160],
    ...over,
  } as MeasurementResultMessage;
}
const measured = (m: MeasurementResultMessage) => act(() => useToolsStore.getState().ingestServerMessage(m as unknown as ServerMessage));

const INITIAL = { dsp: useDspStore.getState(), tools: useToolsStore.getState() };
let container: HTMLDivElement;
let root: Root;
const text = (id: string) => q(id)?.textContent ?? "";
const state = () => q("lral")?.dataset.state ?? null;
const tools = () => useToolsStore.getState();
const applyCorrection = () => {
  act(() => tools().applyRoomCorrection(-3));
  engineRuns();
};
const undoCorrection = () => {
  act(() => tools().undoRoomCorrection());
  engineRuns();
};
const press = (id: string) => {
  click(q(id));
  engineRuns();
};
/** A felület saját értéke is a motoré (egy későbbi kézi állítás különben hamis késleltetést küldene). */
const inSync = () => expect(useDspStore.getState().outstage).toMatchObject(heard());

beforeAll(loadI18nAndRo);
beforeEach(() => {
  localStorage.clear();
  forgetAsks();
  useDspStore.setState(INITIAL.dsp, true);
  useToolsStore.setState(INITIAL.tools, true);
  useLrAlignStore.setState({ memory: null, phase: "idle", check: null, skipped: null });
  vi.useRealTimers();
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "tools", toolsPage: "measure" });
  useSystemStore.setState({ activeModal: null, lastStatus: null });
  useDspStore.setState({ caps: ["room_analysis", ROOM_VERIFY_CAP, PROFILE_CHAIN_CAP] });
  resetMeasure("response");
  eng = { on: false, out: { ...ZERO, invertL: 0, invertR: 0, dither: 0, bits: 24 } };
  silent = false;
  sendState();
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
  act(() => root.render(<ResultPage t={tt} wheelZoom="ctrl" />));
  sent.length = 0;
  taken = 0;
});
afterEach(() => {
  act(() => root.unmount());
  container.remove();
  vi.useRealTimers();
});

describe("a kérdés", () => {
  it("megmondja, melyik hangfal, mennyivel, és mi fog történni; feltételesen szól a térhatásról", () => {
    measured(result(0.25, -1.2));
    expect(state()).toBe("ask");
    expect(text("lral-title")).toBe("A jobb hangfal 0,25 ms-mal később szól, és 1,2 dB-lel halkabb. Kiegyenlítsem?");
    expect(text("lral-text")).toBe(
      "A mérés helyén ülve a középre kevert hangok, például az énekes, pontosabban középre kerülhetnek. " +
        "A bal hangfal ennyivel később és halkabban szól majd. Semmit nem erősít, és egy gombbal visszavonható."
    );
  });

  it.each([
    [0.25, 1.2, "A jobb hangfal 0,25 ms-mal később szól, a bal hangfal pedig 1,2 dB-lel halkabb.", "A bal hangfal ennyivel később, a jobb hangfal pedig ennyivel halkabban szól majd."],
    [-0.25, 1.2, "A bal hangfal 0,25 ms-mal később szól, és 1,2 dB-lel halkabb.", "A jobb hangfal ennyivel később és halkabban szól majd."],
    [-0.25, 0.1, "A bal hangfal 0,25 ms-mal később szól.", "A jobb hangfal ennyivel később szól majd."],
    [0.02, -1.2, "A jobb hangfal 1,2 dB-lel halkabb.", "A bal hangfal ennyivel halkabban szól majd."],
  ])("%d ms, %d dB", (d, l, ask, does) => {
    measured(result(d, l));
    expect(text("lral-title")).toBe(`${ask} Kiegyenlítsem?`);
    expect(text("lral-text")).toContain(does);
  });

  it("több pontnál az első pont (a hallgatóhely) számít, nem az átlag", () => {
    const m = result(0.25, -1.2, { lr_delay_ms: 1.6, lr_level_diff_db: 2, point_count: 2 });
    m.points = [...m.points!, { id: 2, snr_db: 40, peak_db: -12, lr_delay_ms: 3, lr_level_diff_db: 5 }];
    measured(m);
    expect(text("lral-title")).toContain("0,25 ms");
  });

  it.each([
    ["régi motor vagy törölt első pont", () => measured(result(null, 0))],
    ["telefonos mérés", () => measured(result(0.25, -1.2, {}, { mic_id: "remote:phone:abc:usb:mic" }))],
    ["egy csatorna mérése", () => measured(result(0.25, -1.2, { channel: "left" }))],
    ["külön zóna", () => (measured(result(0.25, -1.2)), act(() => useDspStore.setState({ editZone: 1 })))],
    ["aktív keresztváltó", () => (measured(result(0.25, -1.2)), act(() => useDspStore.setState({ multiout: { enabled: true, mode: "crossover" } as never })))],
    ["fájlból betöltött mérés", () => (measured(result(0.25, -1.2)), act(() => useToolsStore.setState((s) => ({ room: { ...s.room, loadedFromFile: true } }))))],
  ])("nincs sáv: %s", (_n, go) => {
    go();
    expect(state()).toBeNull();
  });

  it("kis különbségnél nem kérdez, csak megmondja", () => {
    measured(result(0.05, 0.3));
    expect(state()).toBe("even");
    expect(text("lral-title")).toBe(tt("lral.even"));
    expect(q("btn-lral-apply")).toBeNull();
  });

  it("„Most nem”: ennél a mérésnél nem kérdez, az újnál igen", () => {
    measured(result(0.25, -1.2));
    press("btn-lral-skip");
    expect(state()).toBeNull();
    expect(sent).toHaveLength(0);
    measured(result(0.25, -1.2, {}, { id: 2, measured_at: 2000 }));
    expect(state()).toBe("ask");
  });
});

describe("amikor nem ajánljuk", () => {
  it.each([
    ["wiring", () => result(0.25, -1.2, {}, {}, "both"), () => tt("lral.no.wiring")],
    ["noise", () => result(0.25, -1.2, {}, { snr_db: 15 }), () => tt("lral.no.noise")],
    ["delay", () => result(4, -1.2), () => "A 4,00 ms (kb. 137 cm) túl nagy különbség."],
    ["level", () => result(0.25, -8), () => "A 8,0 dB túl nagy különbség."],
  ])("%s: okkal, gomb és térhatás-mondat nélkül", (reason, make, want) => {
    measured(make());
    expect(state()).toBe("no");
    expect(text("lral-text")).toContain(want());
    expect(text("lral-text")).not.toContain(tt("lral.stage"));
    expect(q("btn-lral-apply")).toBeNull();
    expect(q("btn-lral-wiring") !== null).toBe(reason === "wiring");
    expect(q("btn-lral-new")).not.toBeNull();
  });
});

describe("kiegyenlítés és visszavonás", () => {
  it.each([
    [0.25, -1.2, { delayL: 0.25, delayR: 0, gainL: -1.2, gainR: 0 }],
    [0.25, 1.2, { delayL: 0.25, delayR: 0, gainL: 0, gainR: -1.2 }],
    [-0.25, -1.2, { delayL: 0, delayR: 0.25, gainL: -1.2, gainR: 0 }],
    [-0.25, 1.2, { delayL: 0, delayR: 0.25, gainL: 0, gainR: -1.2 }],
  ])("%d ms, %d dB: a motorhoz a helyes oldal megy, majd minden visszaáll", (d, l, want) => {
    measured(result(d, l));
    press("btn-lral-apply");
    expect(eng.on).toBe(true);
    expect(heard()).toEqual(want);
    expect(state()).toBe("done");
    inSync();
    press("btn-lral-undo");
    expect(eng.on).toBe(false);
    expect(heard()).toEqual(ZERO);
    expect(state()).toBe("ask");
    expect(localStorage.getItem(LR_ALIGN_KEY)).toBeNull();
  });

  it("a kész sáv: a kiegyenlített oldal, nem bitpontos, még nincs visszamérve", () => {
    measured(result(0.25, -1.2));
    press("btn-lral-apply");
    expect(text("lral-title")).toBe("Kiegyenlítve: a bal hangfal 0,25 ms-mal később és 1,2 dB-lel halkabban szól");
    expect(text("lral-text")).toContain(tt("lral.notChecked"));
    expect(text("lral-text")).toContain(tt("lral.notBitPerfect"));
  });

  it("„kiegyenlítve” csak a motor visszaigazolása után; ha az elmarad, hibát mond, és újra próbálható", () => {
    vi.useFakeTimers();
    measured(result(0.25, -1.2));
    silent = true;
    press("btn-lral-apply");
    expect(state()).toBe("wait");
    act(() => vi.advanceTimersByTime(LR_ALIGN_CONFIRM_MS + 10));
    expect(state()).toBe("ask");
    expect(q("lral-failed")).not.toBeNull();
    inSync();
    silent = false;
    press("btn-lral-apply");
    expect(state()).toBe("done");
    expect(q("lral-failed")).toBeNull();
  });

  it.each([
    [0.25, -1.2, { delayL: 8.25, delayR: 8, gainL: -7.2, gainR: -6 }],
    [-0.25, 1.2, { delayL: 8, delayR: 8.25, gainL: -6, gainR: -7.2 }],
  ])("közös −6 dB és 8 ms: a hang nem hangosodik, a visszavonás az eredetit adja (%d ms, %d dB)", (d, l, want) => {
    const was = { delayL: 8, delayR: 8, gainL: -6, gainR: -6 };
    eng = { on: true, out: { ...eng.out, ...was } };
    sendState();
    measured(result(d, l));
    press("btn-lral-apply");
    expect(heard()).toEqual(want);
    expect(state()).toBe("done");
    press("btn-lral-undo");
    expect(heard()).toEqual(was);
    expect(eng.on).toBe(true);
  });

  it("a motor határán túli késleltetésnél nincs ajánlat", () => {
    eng = { on: true, out: { ...eng.out, delayL: 49.9, delayR: 49.9 } };
    sendState();
    measured(result(0.25, -1.2));
    expect(state()).toBeNull();
  });

  it("csak a kért részt nézi: a kézi szintkülönbség mellett is kész, nem kérdez újra", () => {
    eng = { on: true, out: { ...eng.out, gainR: -3 } };
    sendState();
    measured(result(0.25, 0.1));
    press("btn-lral-apply");
    expect(state()).toBe("done");
    expect(heard()).toEqual({ delayL: 0.25, delayR: 0, gainL: 0, gainR: -3 });
  });

  it("újraigazításnál elmaradó válasz: az előző igazítás és a visszavonása megmarad; a késve jövő válasz érvényes", () => {
    vi.useFakeTimers();
    measured(result(0.25, -1.2));
    press("btn-lral-apply");
    measured(result(-0.5, 2, {}, { id: 2, measured_at: 2000 }));
    silent = true;
    press("btn-lral-apply");
    act(() => vi.advanceTimersByTime(LR_ALIGN_CONFIRM_MS + 10));
    expect(q("lral-failed")).not.toBeNull();
    expect(useLrAlignStore.getState().memory?.set).toEqual({ delayL: 0.25, delayR: 0, gainL: -1.2, gainR: 0 });
    // A motor mégis megkapta: a hibajelzés eltűnik, a visszavonás az első igazítás elé visz
    eng.out = { ...eng.out, delayL: 0, delayR: 0.5, gainL: 0, gainR: -2 };
    sendState();
    expect(q("lral-failed")).toBeNull();
    expect(state()).toBe("done");
    silent = false;
    press("btn-lral-undo");
    expect(heard()).toEqual(ZERO);
    expect(eng.on).toBe(false);
  });

  it("a kapcsolónál a motor nyers állása számít, nem a kattintás után tartott", () => {
    measured(result(0.25, -1.2));
    click(q("btn-lral-apply"));
    push({ type: "state", reason: "sync", modules: { outstage: 0 }, outstage: { ...eng.out, delayL: 0.25, gainL: -1.2 } });
    expect(state()).toBe("wait");
    engineRuns();
    expect(state()).toBe("done");
  });

  it("helyben megfordított jobb csatorna: a kikapcsolt modult nem kapcsolja be", () => {
    measured(result(0.25, -1.2));
    act(() => useDspStore.getState().setOutstage({ invertR: true }));
    expect(q("btn-lral-apply")).toBeNull();
    expect(q("btn-lral-module")).not.toBeNull();
  });

  it("felülírja a régi kézi értéket, nem adja hozzá, és ki is írja; a visszavonás azt hozza vissza", () => {
    eng = { on: true, out: { ...eng.out, delayL: 0, delayR: 0.4, gainL: 0, gainR: -3 } };
    sendState();
    measured(result(0.25, -1.2));
    expect(text("lral-text")).toContain("A mostani 0,40 ms · 3,0 dB helyett.");
    press("btn-lral-apply");
    expect(heard()).toEqual({ delayL: 0.25, delayR: 0, gainL: -1.2, gainR: 0 });
    press("btn-lral-undo");
    expect(eng.on).toBe(true);
    expect(heard()).toEqual({ delayL: 0, delayR: 0.4, gainL: 0, gainR: -3 });
  });

  it("kézi átállítás után nincs visszavonás, és az új érték marad", () => {
    measured(result(0.25, -1.2));
    press("btn-lral-apply");
    act(() => useDspStore.getState().setOutstage({ delayL: 1 }));
    sent.push({ type: "get_state" } as ClientMessage);
    engineRuns();
    expect(q("btn-lral-undo")).toBeNull();
    expect(state()).toBe("ask");
    expect(eng.out.delayL).toBe(1);
  });

  it("kikapcsolt modul eltett értékkel: nem kapcsolja be magától, a modulhoz vezet", () => {
    eng.out.dither = 1;
    sendState();
    measured(result(0.25, -1.2));
    expect(q("btn-lral-apply")).toBeNull();
    expect(text("lral-text")).toContain(tt("lral.moduleOff", { module: tt("os.title") }));
    press("btn-lral-module");
    expect(useAppStore.getState().activeView).toBe("sound");
    expect(sent.filter((m) => m.type.startsWith("set_"))).toEqual([]);
  });

  it("384 kHz fölött nem állítja, hogy szól", () => {
    measured(result(0.25, -1.2));
    press("btn-lral-apply");
    act(() => useSystemStore.setState({ lastStatus: { type: "status", sr: 768000 } as never }));
    expect(text("lral-text")).toContain(tt("lral.bypassed"));
    expect(text("lral-text")).not.toContain(tt("lral.notBitPerfect"));
  });

  it("új mérés szerint magától egyforma: a régi igazítás visszavonását ajánlja", () => {
    measured(result(0.25, -1.2));
    press("btn-lral-apply");
    measured(result(0, 0, {}, { id: 2, measured_at: 2000 }));
    expect(text("lral-title")).toBe(tt("lral.stale"));
    press("btn-lral-undo");
    expect(heard()).toEqual(ZERO);
    expect(state()).toBe("even");
  });

  it("új mérés más értékkel: újra kérdez, és a visszavonás az első igazítás előttihez vezet", () => {
    measured(result(0.25, -1.2));
    press("btn-lral-apply");
    measured(result(-0.5, 0.1, {}, { id: 2, measured_at: 2000 }));
    expect(state()).toBe("ask");
    press("btn-lral-apply");
    // A most nem kért szint régi igazítása is megszűnt
    expect(heard()).toEqual({ delayL: 0, delayR: 0.5, gainL: 0, gainR: 0 });
    press("btn-lral-undo");
    expect(heard()).toEqual(ZERO);
    expect(eng.on).toBe(false);
  });

  it("mentés: a „Teljes lánc” profilba megy", () => {
    const save = vi.fn();
    act(() => useDspStore.setState({ savePresetAs: save }));
    measured(result(0.25, -1.2));
    press("btn-lral-apply");
    click(q("btn-lral-save"));
    const ok = [...document.querySelectorAll("button")].find((b) => b.textContent === tt("lib.save"))!;
    click(ok);
    expect(save).toHaveBeenCalledWith(tt("rw.defaultProfileName"), true);
  });
});

describe("az aktív profil", () => {
  const entry = (extra: object) => ({ bands: [], preamp: 0, ...extra });
  const doc = (active: string, presets: object) => act(() => useDspStore.setState({ presetsDoc: { version: 1, active, presets } as never }));
  const saves = () => sent.filter((m) => m.type === "save_presets");
  const CHAIN = (o: object) => entry({ chain: { v: 1, modules: { outstage: 1 }, outstage: o } });

  it.each([
    ["Teljes lánc", CHAIN({ ...ZERO, invertL: 0, invertR: 0 })],
    ["késleltetést tároló", entry({ delayLMs: 0, delayRMs: 1 })],
  ])("%s profilba az igazítás és a visszavonás nem íródik magától", (_n, p) => {
    vi.useFakeTimers();
    doc("Fejhallgató", { Fejhallgató: p });
    measured(result(0.25, -1.2));
    press("btn-lral-apply");
    act(() => vi.advanceTimersByTime(2000));
    press("btn-lral-undo");
    act(() => vi.advanceTimersByTime(2000));
    expect(saves()).toEqual([]);
    expect(useDspStore.getState().presetsDoc.presets["Fejhallgató"]).toEqual(p);
    // Ellenpróba: a felhasználó saját állítása továbbra is mentődik
    act(() => useDspStore.getState().setModuleEnabled("outstage", true));
    act(() => useDspStore.getState().setOutstage({ delayR: 3 }));
    act(() => vi.advanceTimersByTime(2000));
    expect(saves().length).toBeGreaterThan(0);
  });

  it("profilváltás vagy láncos mentés után nincs visszavonás egy régi állásra, de a korrekció után is megmarad", () => {
    doc("A", { A: entry({}), Hangfal: CHAIN({}) });
    measured(result(0.25, -1.2));
    press("btn-lral-apply");
    expect(q("btn-lral-undo")).not.toBeNull();
    const set = heard();
    doc("Hangfal", { A: entry({}), Hangfal: CHAIN(set) });
    expect(state()).toBe("done");
    expect(q("btn-lral-undo")).toBeNull();
    act(() => useLrAlignStore.getState().undo());
    engineRuns();
    expect(heard()).toEqual(set);
    // Ugyanabba a profilba mentve is a profil része lett
    doc("A", { A: CHAIN(set) });
    expect(q("btn-lral-undo")).toBeNull();
    applyCorrection();
    expect(heard()).toEqual(set);
    undoCorrection();
    expect(heard()).toEqual(set);
  });
});

describe("együtt a szobakorrekcióval", () => {
  // A kézi közös 1,5 ms-ra kerül rá a különbség
  const SET = { delayL: 1.75, delayR: 1.5, gainL: -1.2, gainR: 0 };
  beforeEach(() => {
    // Kézi, közös késleltetés a mérés előtt: a korrekció ezt nullázza, a visszavonása visszahozza
    eng = { on: true, out: { ...eng.out, delayL: 1.5, delayR: 1.5 } };
    sendState();
    measured(result(0.25, -1.2));
  });

  it("igazítás, korrekció, korrekció vissza, igazítás vissza", () => {
    press("btn-lral-apply");
    applyCorrection();
    expect(sent.some((m) => m.type === "apply_measurement")).toBe(true);
    expect(heard()).toEqual(SET);
    expect(state()).toBe("done");
    inSync();
    undoCorrection();
    expect(tools().room.applied).toBe(false);
    expect(heard()).toEqual(SET);
    expect(state()).toBe("done");
    press("btn-lral-undo");
    expect(heard()).toEqual({ ...ZERO, delayL: 1.5, delayR: 1.5 });
  });

  it("korrekció, igazítás, korrekció vissza, igazítás vissza", () => {
    applyCorrection();
    expect(heard()).toEqual(ZERO);
    press("btn-lral-apply");
    undoCorrection();
    expect(heard()).toEqual(SET);
    expect(state()).toBe("done");
    inSync();
    press("btn-lral-undo");
    expect(heard()).toEqual({ ...ZERO, delayL: 1.5, delayR: 1.5 });
  });

  it("igazítás, korrekció, igazítás vissza, korrekció vissza: az igazítás nem tér vissza", () => {
    press("btn-lral-apply");
    applyCorrection();
    press("btn-lral-undo");
    expect(heard()).toEqual({ ...ZERO, delayL: 1.5, delayR: 1.5 });
    undoCorrection();
    expect(heard()).toEqual({ ...ZERO, delayL: 1.5, delayR: 1.5 });
    expect(state()).toBe("ask");
  });

  it("ismételt alkalmazás és egy csatorna alkalmazása után is marad", () => {
    press("btn-lral-apply");
    applyCorrection();
    applyCorrection();
    expect(heard()).toEqual(SET);
    act(() => useToolsStore.setState((s) => ({ room: { ...s.room, result: { ...s.room.result!, channel: "left" } } })));
    applyCorrection();
    expect(heard()).toEqual(SET);
    inSync();
  });

  it("a megfordítást az alkalmazás ma is törli: az igazítás nem hozza vissza", () => {
    press("btn-lral-apply");
    act(() => useDspStore.getState().setOutstage({ invertR: true }));
    engineRuns();
    applyCorrection();
    expect(eng.out.invertR).toBe(0);
    expect(heard()).toEqual(SET);
  });

  it("a dither közbeni kézi állítását az újraállítás nem írja vissza", () => {
    press("btn-lral-apply");
    act(() => useDspStore.getState().setOutstage({ dither: 1 }));
    engineRuns();
    applyCorrection();
    undoCorrection();
    expect(eng.out.dither).toBe(1);
    expect(heard()).toEqual(SET);
  });

  it("igazítás nélkül a korrekció útja a régi: egy üzenettel sem több", () => {
    applyCorrection();
    expect(sent.filter((m) => m.type === "set_outstage" || m.type === "get_state")).toHaveLength(0);
    undoCorrection();
    expect(heard()).toEqual({ ...ZERO, delayL: 1.5, delayR: 1.5 });
  });
});

describe("ellenőrző mérés", () => {
  const verify = (d: number, l: number, n = 1): MeasurementResultMessage =>
    result(0.25, -1.2, {
      recomputed: true,
      verify: true,
      verify_point_count: n,
      verify_points: Array.from({ length: n }, (_, i) => ({ id: 9 + i, snr_db: 40, peak_db: -12, lr_delay_ms: d, lr_level_diff_db: l })),
    });

  it("kiírja az előtte és a mostani különbséget; visszavonás után eltűnik", () => {
    measured(result(0.25, -1.2));
    press("btn-lral-apply");
    measured(verify(0.02, -0.1));
    expect(text("lral-text")).toContain("Visszamérve: előtte 0,25 ms · 1,2 dB, most 0,02 ms · 0,1 dB.");
    expect(text("lral-text")).not.toContain(tt("lral.notChecked"));
    press("btn-lral-undo");
    press("btn-lral-apply");
    expect(text("lral-text")).toContain(tt("lral.notChecked"));
  });

  it("ha maradt eltérés, kimondja", () => {
    measured(result(0.25, -1.2));
    press("btn-lral-apply");
    measured(verify(0.5, -2.4));
    expect(text("lral-text")).toContain(tt("lral.checkedStill", { before: "0,25 ms · 1,2 dB", now: "0,50 ms · 2,4 dB" }));
  });

  it("igazítás nélküli ellenőrzés nem számít visszamérésnek, a kör második helye sem", () => {
    measured(result(0.25, -1.2));
    measured(verify(0.25, -1.2));
    press("btn-lral-apply");
    expect(text("lral-text")).toContain(tt("lral.notChecked"));
    measured(verify(0.02, -0.1, 2));
    expect(text("lral-text")).toContain(tt("lral.notChecked"));
  });

  it("telefonos ellenőrzés nem számít visszamérésnek", () => {
    const mic = { mic_id: "helyi" };
    measured(result(0.25, -1.2, {}, mic));
    press("btn-lral-apply");
    const phone = verify(0.02, -0.1);
    measured({ ...phone, points: [{ ...phone.points![0]!, ...mic }], remote_mic: true });
    expect(text("lral-text")).toContain(tt("lral.notChecked"));
  });

  it("a gomb az ellenőrző mérést nyitja", () => {
    measured(result(0.25, -1.2));
    press("btn-lral-apply");
    click(q("btn-lral-verify"));
    expect(tools().room.verifyMode).toBe(true);
    expect(useSystemStore.getState().activeModal).toBe("roomCorrection");
  });
});