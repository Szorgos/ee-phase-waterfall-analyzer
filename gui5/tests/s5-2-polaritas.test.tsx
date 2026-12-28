/**
 * S5-2: a „Bal–jobb bekötés” kártya (valódi `MeasureInspector`, `MeasureStage`, tárolók; elkapott
 * `sendEngineMessage`, a motor válasza a valódi üzenet-feldolgozón át).
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage, MeasurementResultMessage, LrPolarityLevel, ServerMessage } from "@/ws/protocol";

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

import { nextOutstageAutoOn, OUTSTAGE_AUTO_ON_KEY, outstageRestNeutral } from "@/dsp/outstageNeutral";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { ROOM_VERIFY_CAP, useToolsStore } from "@/store/toolsStore";
import { INVERT_CONFIRM_MS } from "@/views/measure/LrPolarityCard";
import { MeasureInspector } from "@/views/measure/MeasureInspector";
import { MeasureStage } from "@/views/measure/MeasureStage";
import { clickAsync, loadI18nAndRo, q, resetMeasure } from "./measureHarness";

const tt = (key: string, vars?: Record<string, string | number>) => translate("hu", key, vars);

function result(level: LrPolarityLevel | null, over: Partial<MeasurementResultMessage> = {}): MeasurementResultMessage {
  const freqs = [20, 40, 80, 160, 320];
  const flat = freqs.map(() => 0);
  return {
    type: "measurement_result",
    channel: "both",
    snr_db: 42,
    peak_db: -12,
    recommended_preamp_db: -3,
    speaker_low_cutoff_hz: 40,
    point_count: 1,
    points: [{ id: 1, snr_db: 42, peak_db: -12, has_ir: true }],
    freqs,
    measured_dbs: flat,
    target_dbs: flat,
    bands: [],
    delay_ms: 0,
    inverted: false,
    recomputed: false,
    lr_level_diff_db: 2.4,
    lr_delay_ms: 0.3,
    lr_polarity_differs: level === "both" || level === "broadband_only",
    ...(level
      ? { lr_bass_j_normal: 0.112, lr_bass_j_inverted: 0.876, lr_polarity_level: level, lr_bass_band_hz: [40, 160] }
      : {}),
    ...over,
  } as MeasurementResultMessage;
}

const verify = (level: LrPolarityLevel, over: Partial<MeasurementResultMessage> = {}) =>
  result(level, {
    recomputed: true,
    verify: true,
    verify_point_count: 1,
    verify_points: [{ id: 9, snr_db: 40, peak_db: -12 }],
    lr_bass_j_normal: 0.913,
    lr_bass_j_inverted: 0.087,
    ...over,
  });

/** A motor `state` üzenete a kimeneti fokozattal. */
function engineState(on: boolean, invertL: boolean, invertR: boolean, over: Record<string, unknown> = {}): void {
  act(() =>
    useDspStore.getState().ingestServerMessage({
      type: "state",
      modules: { outstage: on },
      outstage: { delayL: 1.5, delayR: 0, gainL: 0, gainR: -2, invertL, invertR, dither: 1, bits: 24 },
      ...over,
    } as unknown as ServerMessage)
  );
}
const measured = (m: MeasurementResultMessage) =>
  act(() => useToolsStore.getState().ingestServerMessage(m as unknown as ServerMessage));

const INITIAL = { dsp: useDspStore.getState(), tools: useToolsStore.getState() };
let container: HTMLDivElement;
let root: Root;

beforeAll(loadI18nAndRo);
beforeEach(() => {
  useDspStore.setState(INITIAL.dsp, true);
  useToolsStore.setState(INITIAL.tools, true);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "tools", toolsPage: "measure" });
  useSystemStore.setState({ activeModal: null });
  useDspStore.setState({ caps: ["room_analysis", ROOM_VERIFY_CAP] });
  resetMeasure("response");
  engineState(true, false, false);
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
  act(() => root.render(<MeasureInspector />));
  sent.length = 0;
});
afterEach(() => {
  act(() => root.unmount());
  container.remove();
  vi.useRealTimers();
});

const text = (id: string) => q(id)?.textContent ?? "";
const outstageMsgs = () => sent.filter((m) => m.type === "set_outstage");

describe("S5-2: a négy szint szövege", () => {
  it.each(["none", "bass_only", "broadband_only", "both"] as const)("%s: saját cím és magyarázat", (level) => {
    measured(result(level));
    expect(q("lrpol-level")?.dataset.level).toBe(level);
    expect(text("lrpol-level")).toBe(tt(`lrpol.${level}.title`) + tt(`lrpol.${level}.text`));
    expect(text("lrpol-numbers")).toBe("Összeadódás 40–160 Hz között: most 11%, az egyik hangfalat megfordítva 88%.");
    expect(text("lrpol-level-diff")).toBe(tt("rw.lrDiffRight", { db: "2.4" }));
    // A bekötési tipp minden jelzésnél, a megfordítás csak a legerősebbnél
    expect(q("lrpol-wiring-tip") !== null).toBe(level !== "none");
    expect(q("btn-lrpol-invert") !== null).toBe(level === "both");
    expect(q("lrpol-swapped")).toBeNull();
  });

  it("a legerősebb jelzés sem állít biztosat, és megnevezi a szobát", () => {
    measured(result("both"));
    expect(text("lrpol-level")).toContain("valószínűleg");
    expect(text("lrpol-level")).toContain("A szoba is okozhat hasonlót");
  });
});

describe("S5-2: régebbi motor", () => {
  it("mezők nélkül nincs kártya, a színpad szinteltérés-sora marad; mezőkkel a kártyára kerül", async () => {
    act(() => root.render(<><MeasureStage /><MeasureInspector /></>));
    const line = tt("rw.lrDiffRight", { db: "2.4" });
    measured(result(null));
    await clickAsync(q("meas-details"));
    expect(q("meas-sec-lrpol")).toBeNull();
    expect(text("meas-summary")).toContain(line);
    measured(result("none"));
    expect(q("meas-sec-lrpol")).not.toBeNull();
    expect(text("meas-summary")).not.toContain(line);
  });
});

describe("S5-2: megfordítás", () => {
  it("csak a polaritás változik, és „megfordítva” csak a motor visszaigazolása után látszik", async () => {
    measured(result("both"));
    await clickAsync(q("btn-lrpol-invert"));
    expect(sent.map((m) => m.type)).toEqual(["set_outstage", "get_state"]);
    // A modul többi értéke a motoré marad, a modulkapcsolóhoz nem nyúl
    expect(outstageMsgs()[0]).toEqual({
      type: "set_outstage", delayL: 1.5, delayR: 0, gainL: 0, gainR: -2, invertL: 0, invertR: 1, dither: 1, bits: 24,
    });
    expect(useDspStore.getState().outstage.invertR).toBe(true);
    expect(text("lrpol-pending")).toBe(tt("lrpol.pending"));
    expect(container.textContent).not.toContain(tt("lrpol.swappedRight"));

    engineState(true, false, true);
    expect(q("lrpol-pending")).toBeNull();
    expect(text("lrpol-swapped")).toContain(tt("lrpol.swappedRight"));
    expect(q("btn-lrpol-invert")).toBeNull();
    expect(text("lrpol-verify")).toContain(tt("lrpol.verifyAdvice"));
    await clickAsync(q("btn-lrpol-verify"));
    expect(useToolsStore.getState().room.verifyMode).toBe(true);
    expect(useSystemStore.getState().activeModal).toBe("roomCorrection");
  });

  it("ha a motor nem igazolja vissza: hiba, nincs „megfordítva”, és a gomb újra nyomható", async () => {
    measured(result("both"));
    vi.useFakeTimers();
    await clickAsync(q("btn-lrpol-invert"));
    engineState(true, false, false);
    expect(q("lrpol-pending")).not.toBeNull();
    act(() => vi.advanceTimersByTime(INVERT_CONFIRM_MS + 10));
    expect(text("lrpol-failed")).toBe(tt("lrpol.failed"));
    expect(q("lrpol-swapped")).toBeNull();
    expect(q("btn-lrpol-invert")!.getAttribute("aria-disabled")).toBeNull();
  });

  it("visszavonás: a motor visszaigazolása után eltűnik a jelzés", async () => {
    engineState(true, false, true);
    measured(result("both"));
    sent.length = 0;
    await clickAsync(q("btn-lrpol-undo"));
    expect(outstageMsgs()[0]).toMatchObject({ invertL: 0, invertR: 0, delayL: 1.5 });
    engineState(true, false, false);
    expect(q("lrpol-swapped")).toBeNull();
    expect(q("btn-lrpol-invert")).not.toBeNull();
  });

  it("kikapcsolt, nem semleges modulnál nem kapcsol be semmit: odavezet", async () => {
    engineState(false, false, false);
    measured(result("both"));
    sent.length = 0;
    expect(q("btn-lrpol-invert")).toBeNull();
    await clickAsync(q("btn-lrpol-module"));
    expect(sent).toEqual([]);
    expect(useDspStore.getState().selectedModule).toBe("outstage");
    expect(useAppStore.getState().activeView).toBe("sound");
  });

  it("zóna szerkesztésekor, mérés közben és kapcsolat nélkül a gomb nem nyomható; betöltött mérésnél nincs", () => {
    measured(result("both"));
    const dis = () => q("btn-lrpol-invert")!.getAttribute("aria-disabled") === "true";
    expect(dis()).toBe(false);
    act(() => useDspStore.setState({ editZone: 2 }));
    expect(dis()).toBe(true);
    expect(q("lrpol-zone")).not.toBeNull();
    act(() => useDspStore.setState({ editZone: 0 }));
    act(() => useToolsStore.setState((s) => ({ room: { ...s.room, sweepRunning: true } })));
    expect(dis()).toBe(true);
    act(() => useToolsStore.setState((s) => ({ room: { ...s.room, sweepRunning: false } })));
    act(() => useAppStore.setState({ connectionPhase: "disconnected" as never }));
    expect(dis()).toBe(true);
    act(() => useToolsStore.getState().loadSavedMeasurement(result("both")));
    expect(q("lrpol-card")).not.toBeNull();
    expect(q("btn-lrpol-invert")).toBeNull();
    expect(q("lrpol-from-file")).not.toBeNull();
  });

  it("a zóna állapota nem írja felül a fő lánc visszaigazolt polaritását", () => {
    engineState(true, false, true, { zone: 2 });
    expect(useDspStore.getState().engineOutstage).toMatchObject({ on: true, invertL: false, invertR: false });
  });
});

describe("S5-2: megfordítás semleges, kikapcsolt modulnál", () => {
  const NEUTRAL = { delayL: 0, delayR: 0, gainL: 0, gainR: 0, invertL: 0, invertR: 0, dither: 0, bits: 24 };
  const st = (on: boolean, patch: Record<string, unknown> = {}, over: Record<string, unknown> = {}) =>
    engineState(on, false, false, { outstage: { ...NEUTRAL, ...patch }, ...over });
  const types = () => sent.map((m) => m.type);

  beforeEach(() => {
    localStorage.clear();
    st(false);
    measured(result("both"));
    sent.length = 0;
  });

  it("egy kattintás megfordít és bekapcsol; előbb a megfordítás megy ki, a felirat a visszaigazolásra vár", async () => {
    expect(q("lrpol-module-off")).toBeNull();
    expect(text("lrpol-invert-hint")).toContain(tt("lrpol.invertModuleHint", { module: tt("os.title") }));
    await clickAsync(q("btn-lrpol-invert"));
    // a kikapcsolt modul értéke némán változik, utána egyetlen (a motorban úsztatott) váltás szól
    expect(sent).toEqual([
      { type: "set_outstage", ...NEUTRAL, invertR: 1 },
      { type: "set_module_outstage", val: 1 },
      { type: "get_state" },
    ]);
    expect(q("lrpol-pending")).not.toBeNull();
    expect(q("lrpol-swapped")).toBeNull();
    // félállapot és elkésett régi állapot nem elég a felirathoz
    st(false, { invertR: 1 });
    expect(q("lrpol-pending")).not.toBeNull();
    expect(q("lrpol-swapped")).toBeNull();
    st(true, { invertR: 1 });
    expect(q("lrpol-pending")).toBeNull();
    expect(text("lrpol-swapped")).toContain(tt("lrpol.swappedRight"));
  });

  it("visszavonás: előbb a modul kapcsol ki, utána törlődik a megfordítás; a kiinduló állapot áll vissza", async () => {
    await clickAsync(q("btn-lrpol-invert"));
    st(true, { invertR: 1 });
    expect(text("lrpol-undo-module")).toBe(tt("lrpol.undoModuleHint", { module: tt("os.title") }));
    expect(localStorage.getItem(OUTSTAGE_AUTO_ON_KEY)).toBe("1");
    sent.length = 0;
    await clickAsync(q("btn-lrpol-undo"));
    expect(sent).toEqual([
      { type: "set_module_outstage", val: 0 },
      { type: "set_outstage", ...NEUTRAL },
      { type: "get_state" },
    ]);
    st(false);
    expect(q("lrpol-pending")).toBeNull();
    expect(q("btn-lrpol-undo")).toBeNull();
    expect(q("btn-lrpol-invert")).not.toBeNull();
    expect(localStorage.getItem(OUTSTAGE_AUTO_ON_KEY)).toBeNull();
  });

  it.each([
    ["a motor szerint közben szint került a modulba", () => st(true, { invertR: 1, gainL: -2 })],
    ["a felhasználó a modul panelén állított késleltetést", () => act(() => useDspStore.getState().setOutstage({ delayL: 2 }))],
    ["a felhasználó maga kapcsolta újra be a modult", () => act(() => useDspStore.getState().setModuleEnabled("outstage", true))],
  ] as const)("ha %s, a visszavonás csak a polaritást törli, a modul bekapcsolva marad", async (_n, change) => {
    await clickAsync(q("btn-lrpol-invert"));
    st(true, { invertR: 1 });
    change();
    const cur = useDspStore.getState().outstage;
    st(true, { ...cur, invertR: 1 });
    expect(q("lrpol-undo-module")).toBeNull();
    sent.length = 0;
    await clickAsync(q("btn-lrpol-undo"));
    expect(types()).toEqual(["set_outstage", "get_state"]);
    expect(sent[0]).toMatchObject({ invertR: 0, delayL: cur.delayL, gainL: cur.gainL });
  });

  it.each([
    ["delayL", 0.5], ["delayR", 0.01], ["gainL", -1], ["gainR", 0.1], ["invertL", 1], ["dither", 1], ["bits", 16],
  ] as const)("eltérő %s: nincs gomb, marad a magyarázat és az odavezetés", (key, v) => {
    st(false, { [key]: v });
    expect(q("btn-lrpol-invert")).toBeNull();
    // a már megfordított bal csatornánál eddig sem volt felajánlás
    expect(q("lrpol-module-off") !== null).toBe(key !== "invertL");
  });

  it("nem ismert állapot (hiányzó vagy ismeretlen mező): marad a magyarázat; állapot nélkül nincs felajánlás", () => {
    const { dither: _d, ...noDither } = NEUTRAL;
    engineState(false, false, false, { outstage: noDither });
    expect(q("btn-lrpol-invert")).toBeNull();
    expect(q("lrpol-module-off")).not.toBeNull();
    st(false, { swap: 0 });
    expect(q("btn-lrpol-invert")).toBeNull();
    expect(q("lrpol-module-off")).not.toBeNull();
    act(() => useDspStore.setState({ engineOutstage: null }));
    expect(q("btn-lrpol-invert")).toBeNull();
    expect(q("lrpol-module-off")).toBeNull();
  });

  it("ha a motor nem igazolja vissza: hiba, a felület saját kapcsolója is visszaáll, és újra próbálható", async () => {
    vi.useFakeTimers();
    await clickAsync(q("btn-lrpol-invert"));
    act(() => vi.advanceTimersByTime(INVERT_CONFIRM_MS + 10));
    expect(text("lrpol-failed")).toBe(tt("lrpol.failed"));
    expect(useDspStore.getState().modules.outstage).toBe(false);
    expect(useDspStore.getState().outstage.invertR).toBe(false);
    expect(useDspStore.getState().outstageAutoOn).toBeNull();
    expect(q("btn-lrpol-invert")!.getAttribute("aria-disabled")).toBeNull();
  });

  it("sikertelen visszavonás után az újabb próba is kikapcsolja a modult", async () => {
    await clickAsync(q("btn-lrpol-invert"));
    st(true, { invertR: 1 });
    vi.useFakeTimers();
    await clickAsync(q("btn-lrpol-undo"));
    act(() => vi.advanceTimersByTime(INVERT_CONFIRM_MS + 10));
    expect(q("lrpol-failed")).not.toBeNull();
    sent.length = 0;
    await clickAsync(q("btn-lrpol-undo"));
    expect(types()).toEqual(["set_module_outstage", "set_outstage", "get_state"]);
  });

  it("a segédfüggvények: minden mező számít; a jelzés csak visszaigazolás után „on”, eltérésre törlődik", () => {
    expect(outstageRestNeutral(NEUTRAL)).toBe(true);
    expect(outstageRestNeutral({ ...NEUTRAL, invertR: 1 })).toBe(true);
    expect(outstageRestNeutral({ ...NEUTRAL, gainL: "x" })).toBeNull();
    expect(outstageRestNeutral(null)).toBeNull();
    const ok = { on: true, invertR: true, restNeutral: true };
    expect(nextOutstageAutoOn("pending", { ...ok, on: false })).toBe("pending");
    expect(nextOutstageAutoOn("pending", ok)).toBe("on");
    expect(nextOutstageAutoOn("on", { ...ok, restNeutral: null })).toBeNull();
    expect(nextOutstageAutoOn(null, ok)).toBeNull();
  });
});

describe("S5-2: ellenőrző mérés", () => {
  it("a nyers jelzés marad, az ellenőrzés eredménye külön látszik, és a megfordítás változásakor eltűnik", () => {
    measured(result("both"));
    engineState(true, false, true);
    measured(verify("none"));
    expect(q("lrpol-level")?.dataset.level).toBe("both");
    expect(q("lrpol-check")?.dataset.level).toBe("none");
    expect(text("lrpol-check")).toBe(tt("lrpol.checkOk", { now: 91 }));
    // Újraszámolás (a motor ekkor ismét a nyers mezőket küldi): az ellenőrzés megmarad
    measured(result("both", { recomputed: true, verify_point_count: 1, verify_points: [{ id: 9, snr_db: 40, peak_db: -12 }] }));
    expect(q("lrpol-check")?.dataset.level).toBe("none");
    engineState(true, false, false);
    expect(q("lrpol-check")).toBeNull();
    engineState(true, false, true);
    expect(q("lrpol-check")).not.toBeNull();
    // Új nyers mérés: a régi ellenőrzés már nem erre vonatkozik
    measured(result("both"));
    expect(q("lrpol-check")).toBeNull();
  });

  it("a megfordítás előtti ellenőrzés nem számít a megfordított állás eredményének", () => {
    measured(result("both"));
    measured(verify("both"));
    engineState(true, false, true);
    expect(q("lrpol-check")).toBeNull();
    expect(text("lrpol-verify")).toContain(tt("lrpol.verifyAdvice"));
  });

  it.each([
    ["both", "lrpol.checkStill"],
    ["bass_only", "lrpol.checkUnsure"],
  ] as const)("%s az ellenőrzésben: %s", (level, key) => {
    measured(result("both"));
    engineState(true, false, true);
    measured(verify(level));
    expect(text("lrpol-check")).toBe(tt(key, { now: 91, inv: 9 }));
  });

  it("rendben mért bekötésnél a bekapcsolva maradt megfordításra figyelmeztet, visszavonással", () => {
    engineState(true, false, true);
    measured(result("none"));
    expect(text("lrpol-swapped")).toContain(tt("lrpol.swappedButOk"));
    expect(q("btn-lrpol-undo")).not.toBeNull();
  });
});
