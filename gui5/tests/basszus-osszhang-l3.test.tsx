/**
 * Basszus-összhang L3: a valódi Mérés-inspektoron, a valódi tárolókon át (csak a WS-küldés van kiváltva).
 * Ellenőrzi: a képesség- és pontfeltételt, a kérés alakját, az eredmény kiírását, az „Alkalmaz” üzeneteit és a pontos
 * „Vissza”-t (a böngésző tárolójával együtt), valamint a hibaszövegeket.
 * A válasz alakja a motor `room/bass_joint_json.hpp` kimenete (L2, `test_core l2` ellenőrzi a mezőket); a számok itt
 * kicsik és kézzel írtak, mert a felület csak megjeleníti és továbbítja őket.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { AnalysisBassJointResult, BassJointModel, ClientMessage, EqBandPayload } from "@/ws/protocol";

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
  switchToClassicUi: () => {},
}));

import { appliedState, BASS_JOINT_UNDO_STORAGE_KEY, looVerdict } from "@/dsp/bassJoint";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useBassJointStore } from "@/store/bassJointStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import { useMeasureStore } from "@/views/measure/measureStore";
import { choose, click, loadI18nAndRo, q, renderMeasure, resetMeasure } from "./measureHarness";

const band = (freq: number, gain: number, q = 1, type = 1): EqBandPayload => ({
  type,
  mode: 0,
  slope: 0,
  freq,
  gain,
  q,
  width: 4,
});

function model(preamp: number, looPassed: boolean, lBands: number, rBands: number, looMean?: number): BassJointModel {
  const ch = (n: number, f0: number) => ({
    level_db: 0,
    max_boost_db: 2,
    above_band_max_db: 0.3,
    bands: Array.from({ length: n }, (_, i) => ({ type: 1, mode: 0, slope: 0, freq: f0 + 10 * i, gain: -3 - i, q: 4 })),
  });
  return {
    rms_before_db: 6.2,
    rms_after_db: 2.1,
    rms_together_before_db: 6.0,
    rms_together_after_db: 2.0,
    preamp_db: preamp,
    q_max_used: 4,
    left: ch(lBands, 40),
    right: ch(rBands, 45),
    points: [
      { point_id: 1, before_db: [0, 6, -4, 2], after_db: [0, 1, -1, 0.5] },
      { point_id: 2, before_db: [1, 5, -6, 1], after_db: [0.5, 1.5, -1.5, 0] },
    ],
    loo: {
      before_db: [6, 6.5],
      after_db: looPassed ? [3, 3.2] : [6.4, 7.5],
      mean_change_db: looMean ?? (looPassed ? -3.1 : 0.7),
      worst_change_db: looPassed ? -2.9 : 1.0,
      passed: looPassed,
      restarts: 0,
    },
  };
}

function result(chosen: "min_phase" | "linear_phase", looPassed = true): AnalysisBassJointResult {
  return {
    type: "analysis_result",
    kind: "bass_joint",
    point_id: 0,
    channel: "both",
    mode: "auto",
    chosen,
    sr: 48000,
    f_lo: 20,
    f_hi: 250,
    max_bands: 30,
    max_boost_db: 6,
    subsonic_hz: 0,
    mono_amount: 0,
    mono_freq_hz: 0,
    decramp: 0,
    current_eq_mode: 0,
    linear_eq_mode: 2,
    fir_spm_modelled: false,
    linear_kernel_rank: 12,
    linear_latency_samples: 6144,
    linear_latency_ms: 128,
    point_ids: [1, 2],
    freq: [30, 60, 120, 240],
    target_db: [0, 0, 0, 0],
    min_phase: model(-2.5, looPassed, 2, 3),
    linear_phase: model(-3.5, looPassed, 3, 2),
    preamp_db: chosen === "linear_phase" ? -3.5 : -2.5,
  };
}

const ORIGINAL_L = [band(100, -2), band(1000, 1.5)];

let host: HTMLDivElement;
let root: Root;

function setRoom(channel: string, pointsWithIr: number) {
  useToolsStore.setState((prev) => ({
    room: {
      ...prev.room,
      channel: "both",
      result: { channel, point_count: pointsWithIr } as never,
      pointCount: pointsWithIr,
      points: Array.from({ length: pointsWithIr }, (_, i) => ({ id: i + 1, snr_db: 40, peak_db: -10, has_ir: true })),
      analysis: {},
      measureError: null,
      sweepRunning: false,
    },
  }));
}

function openSection() {
  if (!q("bj-panel")) click(q("meas-sec-bassjoint-toggle"));
  expect(q("bj-panel")).not.toBeNull();
}

function lastOf<T extends ClientMessage["type"]>(type: T): Extract<ClientMessage, { type: T }> | undefined {
  return [...sent].reverse().find((m) => m.type === type) as Extract<ClientMessage, { type: T }> | undefined;
}

function deliver(msg: unknown) {
  act(() => {
    useToolsStore.getState().ingestServerMessage(msg as never);
    useBassJointStore.getState().ingestServerMessage(msg as never);
  });
}

beforeAll(() => loadI18nAndRo());

beforeEach(() => {
  sent.length = 0;
  localStorage.removeItem(BASS_JOINT_UNDO_STORAGE_KEY);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  useDspStore.setState((s) => ({
    caps: ["library", "room_analysis", "bass_joint"],
    bands: ORIGINAL_L.map((b) => ({ ...b })),
    bandsR: [],
    eqSplit: false,
    preamp: -1,
    eqMode: 0,
    eqLowBands: null,
    editZone: 0,
    modules: { ...s.modules, eq: false, convolver: true },
  }));
  useBassJointStore.setState({
    status: "idle",
    req: null,
    result: null,
    error: null,
    errorPointId: null,
    undo: null,
    settings: { fLo: 20, fHi: 250, maxBands: 30, maxBoostDb: 6, mode: "auto" },
  });
  setRoom("both", 2);
  resetMeasure("response");
  useMeasureStore.setState({ bassJointOpen: false });
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
});

afterEach(() => {
  act(() => root.unmount());
  host.remove();
});

describe("L3: feltételek", () => {
  it("képesség nélkül a rész nem jelenik meg", () => {
    useDspStore.setState({ caps: ["library", "room_analysis"] });
    renderMeasure(root);
    expect(q("meas-sec-bassjoint")).toBeNull();
  });

  it("képességgel megjelenik; nem „both” mérésnél és 1 pontnál kiírja, mi hiányzik, és nincs Számolás gomb", () => {
    setRoom("left", 3);
    renderMeasure(root);
    openSection();
    expect(q("bj-gate")?.textContent).toBe(translate("hu", "bj.gate.notBoth"));
    expect(q("bj-run")).toBeNull();
    act(() => setRoom("both", 1));
    expect(q("bj-gate")?.textContent).toBe(translate("hu", "bj.gate.fewPoints", { n: 1 }));
    expect(q("bj-run")).toBeNull();
    act(() => setRoom("both", 2));
    expect(q("bj-gate")).toBeNull();
    expect(q("bj-run")).not.toBeNull();
  });
});

describe("K30: telefonos pont a sorozatban", () => {
  const setPhone = (micId: string) =>
    act(() =>
      useToolsStore.setState((prev) => {
        const points = prev.room.points.map((p, i) => ({ ...p, mic_id: i === 0 ? micId : "mic1" }));
        return { room: { ...prev.room, points, result: { ...prev.room.result, points } as never } };
      })
    );

  it("nincs számolás és alkalmazás, a teendő kiírva; a pont törlése után újra van", () => {
    renderMeasure(root);
    openSection();
    click(q("bj-run"));
    deliver({ ...result("min_phase"), req: useBassJointStore.getState().req });
    expect((q("bj-apply") as HTMLButtonElement).disabled).toBe(false);
    setPhone("remote:phone:dev1:jack");
    expect(q("bj-gate")?.textContent).toBe(translate("hu", "bj.gate.phone"));
    expect(q("bj-run")).toBeNull();
    expect((q("bj-apply") as HTMLButtonElement).disabled).toBe(true);
    setPhone("mic1");
    expect(q("bj-gate")).toBeNull();
    expect((q("bj-apply") as HTMLButtonElement).disabled).toBe(false);
  });
});

describe("L3: kérés és eredmény", () => {
  it("a kérés a motor alakját küldi a választott beállításokkal, és futás közben jelez", () => {
    renderMeasure(root);
    openSection();
    choose(q("bj-fhi"), "200");
    choose(q("bj-flo"), "25");
    choose(q("bj-maxboost"), "3");
    choose(q("bj-mode"), "min_phase");
    choose(q("bj-maxbands"), "10");
    click(q("bj-run"));
    const req = lastOf("analysis_request") as Record<string, unknown>;
    expect(req).toEqual({
      type: "analysis_request",
      kind: "bass_joint",
      req: useBassJointStore.getState().req,
      f_lo: 25,
      f_hi: 200,
      max_bands: 10,
      max_boost_db: 3,
      mode: "min_phase",
    });
    expect(q("bj-running")).not.toBeNull();
    expect((q("bj-run") as HTMLButtonElement).disabled).toBe(true);
    // Második kattintás futás közben nem küld újat
    const n = sent.length;
    useBassJointStore.getState().request();
    expect(sent.length).toBe(n);
  });

  it("idegen kérés válaszát nem veszi át; a sajátját kiírja (modellek, kihagyásos ellenőrzés, késleltetés, FIR/SPM)", () => {
    renderMeasure(root);
    openSection();
    click(q("bj-run"));
    const req = useBassJointStore.getState().req!;
    deliver({ ...result("linear_phase"), req: "masik" });
    expect(q("bj-result")).toBeNull();
    deliver({ ...result("linear_phase", false), req });
    expect(q("bj-result")).not.toBeNull();
    expect(q("bj-chosen")?.textContent).toBe(
      translate("hu", "bj.chosenLine", { mode: translate("hu", "bj.mode.lin"), n: 2 })
    );
    expect(q("bj-row-min_phase")).not.toBeNull();
    expect(q("bj-row-linear_phase")?.textContent).toContain(translate("hu", "bj.chosen"));
    expect(q("bj-loo-fail")?.textContent).toBe(translate("hu", "bj.looFail", { mean: "0.7", worst: "1.0" }));
    expect(q("bj-latency")?.textContent).toContain(translate("hu", "bj.latency", { ms: "128.0" }));
    expect(q("bj-latency")?.textContent).toContain(translate("hu", "bj.firSpmNote"));
    expect(q("bj-chart")).not.toBeNull();
    // IIR-ről FFT-re váltana: előre szól, hogy a teljes EQ-ra hat
    expect(q("bj-mode-warn")?.textContent).toBe(translate("hu", "bj.plan.modeToFft", { hi: 250 }));
    // Magától semmit nem állított be
    expect(sent.some((m) => m.type === "set_eq" || m.type === "set_eq_mode" || m.type === "set_preamp")).toBe(false);
  });
});

describe("L3: Alkalmaz és pontos Vissza", () => {
  it("az Alkalmaz a meglévő üzenetekkel ír; a Vissza a pillanatképet állítja vissza (újratöltés után is)", () => {
    renderMeasure(root);
    openSection();
    click(q("bj-run"));
    deliver({ ...result("linear_phase"), req: useBassJointStore.getState().req });
    expect(q("bj-plan")?.textContent).toContain(translate("hu", "bj.plan.convOff"));
    sent.length = 0;
    click(q("bj-apply"));

    const lin = result("linear_phase").linear_phase!;
    const exp = (bs: typeof lin.left.bands) => bs.map((b) => ({ ...b, width: 4 }));
    expect(lastOf("set_eq_mode")?.val).toBe(2);
    const eq = lastOf("set_eq")!;
    expect(eq.split).toBe(1);
    // A 250 Hz alatti meglévő sáv (100 Hz) helyére a javaslat került; az 1 kHz-es megmaradt
    expect(eq.bands).toEqual([...exp(lin.left.bands), ORIGINAL_L[1]]);
    expect(eq.bandsR).toEqual([...exp(lin.right.bands), ORIGINAL_L[1]]);
    expect(eq.preamp).toBe(-3.5);
    expect(lastOf("set_preamp")?.val).toBe(-3.5);
    // A konvolver előbb ki, az EQ utána be
    const conv = sent.findIndex((m) => m.type === "set_module_convolver" && (m as { val: number }).val === 0);
    const eqOn = sent.findIndex((m) => m.type === "set_module_eq" && (m as { val: number }).val === 1);
    expect(conv).toBeGreaterThanOrEqual(0);
    expect(eqOn).toBeGreaterThan(conv);
    expect(q("bj-applied")?.textContent).toBe(translate("hu", "bj.appliedActive"));
    expect(localStorage.getItem(BASS_JOINT_UNDO_STORAGE_KEY)).not.toBeNull();

    // Újratöltés: a tároló a böngésző tárolójából olvassa vissza a pillanatképet
    const fresh = JSON.parse(localStorage.getItem(BASS_JOINT_UNDO_STORAGE_KEY)!);
    expect(fresh.v).toBe(1);
    expect(fresh.before.bands).toEqual(ORIGINAL_L);
    expect(fresh.before.convOn).toBe(true);

    // Kézi EQ-változás után a felirat már nem állítja, hogy él
    act(() => useDspStore.setState((s) => ({ bands: [...s.bands.slice(0, -1), band(1000, 3)] })));
    expect(q("bj-applied")?.textContent).toBe(translate("hu", "bj.appliedChanged"));

    sent.length = 0;
    click(q("bj-undo"));
    const back = lastOf("set_eq")!;
    expect(back.bands).toEqual(ORIGINAL_L);
    expect(back.split).toBe(0);
    expect(back.bandsR).toBeUndefined();
    expect(back.preamp).toBe(-1);
    expect(lastOf("set_eq_mode")?.val).toBe(0);
    expect(sent.some((m) => m.type === "set_module_eq" && (m as { val: number }).val === 0)).toBe(true);
    expect(sent.some((m) => m.type === "set_module_convolver" && (m as { val: number }).val === 1)).toBe(true);
    const d = useDspStore.getState();
    expect(d.bands).toEqual(ORIGINAL_L);
    expect(d.eqSplit).toBe(false);
    expect(d.preamp).toBe(-1);
    expect(d.eqMode).toBe(0);
    expect(d.modules.eq).toBe(false);
    expect(d.modules.convolver).toBe(true);
    expect(localStorage.getItem(BASS_JOINT_UNDO_STORAGE_KEY)).toBeNull();
    expect(q("bj-applied")).toBeNull();
  });

  it("K21: a lineáris fázisú javaslat a mély sávokat „Végig lineáris”-ra váltja, előre kiírja, és a Vissza visszaállítja", () => {
    useDspStore.setState({ eqLowBands: 0 });
    renderMeasure(root);
    openSection();
    click(q("bj-run"));
    deliver({ ...result("linear_phase"), req: useBassJointStore.getState().req });
    // IIR-ről váltva a módváltás szövege mondja ki; ha már FFT szól pontos mély sávokkal, külön szöveg
    expect(q("bj-mode-warn")?.textContent).toContain("„Mély sávok” beállítás „Végig lineáris” lesz");
    expect(q("bj-low-bands-warn")).toBeNull();
    act(() => useDspStore.setState({ eqMode: 2 }));
    expect(q("bj-mode-warn")).toBeNull();
    expect(q("bj-low-bands-warn")?.textContent).toBe(translate("hu", "bj.plan.lowBandsLinear"));
    act(() => useDspStore.setState({ eqLowBands: 1 }));
    expect(q("bj-low-bands-warn")).toBeNull();
    act(() => useDspStore.setState({ eqMode: 0, eqLowBands: 0 }));
    sent.length = 0;
    click(q("bj-apply"));
    expect(lastOf("set_eq_mode")).toMatchObject({ val: 2, eqLowBands: 1 });
    expect(lastOf("set_preamp")?.val).toBe(-3.5);
    expect(useDspStore.getState().eqLowBands).toBe(1);
    expect(q("bj-applied")?.textContent).toBe(translate("hu", "bj.appliedActive"));
    sent.length = 0;
    click(q("bj-undo"));
    expect(lastOf("set_eq_mode")).toMatchObject({ val: 0, eqLowBands: 0 });
    expect(useDspStore.getState().eqLowBands).toBe(0);
    expect(useDspStore.getState().preamp).toBe(-1);
  });

  it("K21: a minimálfázisú javaslat a mély sávok beállításához nem nyúl", () => {
    useDspStore.setState({ eqMode: 2, eqLowBands: 0 });
    renderMeasure(root);
    openSection();
    click(q("bj-run"));
    deliver({ ...result("min_phase"), req: useBassJointStore.getState().req });
    expect(q("bj-low-bands-warn")).toBeNull();
    sent.length = 0;
    click(q("bj-apply"));
    expect(lastOf("set_eq_mode")?.val).toBe(0);
    expect(lastOf("set_eq_mode")).not.toHaveProperty("eqLowBands");
    expect(useDspStore.getState().eqLowBands).toBe(0);
  });

  it("csatornánként 32 sáv fölött nem alkalmazható; nem fő kimenet szerkesztésekor sem", () => {
    useDspStore.setState({ bands: Array.from({ length: 31 }, (_, i) => band(300 + 100 * i, 1)) });
    renderMeasure(root);
    openSection();
    click(q("bj-run"));
    deliver({ ...result("min_phase"), req: useBassJointStore.getState().req });
    expect(q("bj-over")?.textContent).toBe(translate("hu", "bj.plan.overLimit", { max: 32 }));
    expect((q("bj-apply") as HTMLButtonElement).disabled).toBe(true);
    act(() => useDspStore.setState({ bands: ORIGINAL_L.map((b) => ({ ...b })), editZone: 1 }));
    expect(q("bj-zone")).not.toBeNull();
    expect((q("bj-apply") as HTMLButtonElement).disabled).toBe(true);
    expect(useBassJointStore.getState().apply()).toBe(false);
  });
});

describe("L3: nincs mit javítani, és a felirat a motor tükréből jön", () => {
  it("0 sávnál és 0 dB előerősítésnél az Alkalmaz nem aktív, és a felirat tényszerű", () => {
    renderMeasure(root);
    openSection();
    click(q("bj-run"));
    const empty = { ...result("min_phase"), min_phase: model(0, true, 0, 0, 0), linear_phase: model(0, true, 0, 0, 0) };
    deliver({ ...empty, req: useBassJointStore.getState().req });
    expect(q("bj-nothing")?.textContent).toBe(translate("hu", "bj.plan.nothing"));
    expect(q("bj-plan")).toBeNull();
    expect(q("bj-mode-warn")).toBeNull();
    expect((q("bj-apply") as HTMLButtonElement).disabled).toBe(true);
    sent.length = 0;
    expect(useBassJointStore.getState().apply()).toBe(false);
    expect(sent.length).toBe(0);
    expect(q("bj-applied")).toBeNull();
    expect(localStorage.getItem(BASS_JOINT_UNDO_STORAGE_KEY)).toBeNull();
  });

  it("„élnek” csak akkor, ha a motor tükrében a sávhatár alatt ténylegesen van sáv", () => {
    const hi = band(1000, 1.5);
    const cur = { bands: [hi], bandsR: [hi], eqSplit: true, preamp: 0, eqMode: 0, eqOn: true, convOn: false };
    const plan = { bandsL: [hi], bandsR: [hi], eqMode: 0, fHi: 250 };
    expect(appliedState(plan, cur)).toBe("none");
    const low = band(60, -4);
    expect(appliedState({ ...plan, bandsL: [low, hi] }, { ...cur, bands: [low, hi] })).toBe("active");
    expect(appliedState({ ...plan, bandsL: [low, hi] }, { ...cur, bands: [low, hi], eqOn: false })).toBe("changed");
    expect(appliedState({ ...plan, bandsL: [low, hi] }, { ...cur, bands: [band(60, -2), hi] })).toBe("changed");
  });

  it("a kihagyásos szöveg a tényleges eredményt mondja (javít / nem változik / figyelmeztetés)", () => {
    const loo = (passed: boolean, mean: number) => ({ ...model(0, passed, 1, 1, mean).loo });
    expect(looVerdict(loo(true, -0.5))).toBe("improves");
    expect(looVerdict(loo(true, -0.1))).toBe("improves");
    expect(looVerdict(loo(true, -0.05))).toBe("neutral");
    expect(looVerdict(loo(true, 0))).toBe("neutral");
    expect(looVerdict(loo(true, 0.05))).toBe("neutral");
    expect(looVerdict(loo(true, 0.2))).toBe("fail");
    expect(looVerdict(loo(false, -1))).toBe("fail");

    renderMeasure(root);
    openSection();
    click(q("bj-run"));
    deliver({ ...result("min_phase"), req: useBassJointStore.getState().req });
    expect(q("bj-loo-ok")?.textContent).toBe(translate("hu", "bj.looOk", { db: "3.1" }));
    click(q("bj-run"));
    const flat = { ...result("min_phase"), min_phase: model(-1, true, 1, 1, 0.02) };
    deliver({ ...flat, req: useBassJointStore.getState().req });
    expect(q("bj-loo-ok")).toBeNull();
    expect(q("bj-loo-neutral")?.textContent).toBe(translate("hu", "bj.looNeutral", { mean: "0.0" }));
  });

  it("a jelmagyarázat rövid neveket kap", () => {
    renderMeasure(root);
    openSection();
    click(q("bj-run"));
    deliver({ ...result("min_phase"), req: useBassJointStore.getState().req });
    const text = q("bj-result")?.textContent ?? "";
    expect(text).toContain("P1 EQ");
    expect(text).toContain("P2 EQ");
    expect(translate("hu", "bj.curve.after", { n: 12 }).length).toBeLessThanOrEqual(6);
  });
});

describe("L3: hibaszövegek", () => {
  it.each([
    ["BUSY", undefined],
    ["TOO_FEW_POINTS", undefined],
    ["BAD_POINT", 3],
    ["GRID_MISMATCH", undefined],
    ["UNAUTHORIZED", undefined],
    ["VALAMI_UJ", undefined],
  ])("%s: érthető szöveg, a Számolás újra indítható", (code, pointId) => {
    renderMeasure(root);
    openSection();
    click(q("bj-run"));
    const req = useBassJointStore.getState().req;
    // Más lépés vagy más kérés hibája nem az övé
    deliver({ type: "measurement_error", step_id: "analysis_bass_joint", error: "BUSY", req: "masik" });
    expect(q("bj-error")).toBeNull();
    deliver({
      type: "measurement_error",
      step_id: "analysis_bass_joint",
      kind: "bass_joint",
      error: code,
      req,
      ...(pointId ? { point_id: pointId } : {}),
    });
    const key = code === "VALAMI_UJ" ? "bj.err.other" : `bj.err.${code}`;
    expect(q("bj-error")?.textContent).toBe(translate("hu", key, { point: pointId ?? "–" }));
    expect(q("bj-error")?.textContent).not.toMatch(/^bj\./);
    expect((q("bj-run") as HTMLButtonElement).disabled).toBe(false);
  });

  it("angolul is van szöveg, és egyik felirat sem kulcs", () => {
    act(() => useAppStore.setState({ lang: "en" }));
    renderMeasure(root);
    openSection();
    click(q("bj-run"));
    deliver({ ...result("min_phase"), req: useBassJointStore.getState().req });
    const text = q("bj-panel")!.textContent!;
    expect(q("meas-sec-bassjoint-toggle")?.textContent).toContain("Bass harmony");
    expect(text).toContain("Check on left-out points");
    expect(text).not.toMatch(/bj\.[a-z]/);
  });
});
