/**
 * U3d: az inspektor „Ellenőrzés” része (valódi `MeasureInspector`, `VerifyPanel`, `PointList`, `CorrectionPanel`,
 * elkapott `sendEngineMessage`). Ellenőrzi:
 *  - mind a 6 leállási ok szövegét, és hogy leálláskor nincs alkalmazógomb;
 *  - a javaslattáblázat sorait (régi → új, „új” jelölés, összecsukott változatlanok), az előerősítést, a völgyeket;
 *  - a sávonkénti eltérést egy ismert görbén (pontos oktávhatár), és hogy a fejléc kimondja a simítást;
 *  - a „javult / romlott” szót a két RMS összevetéséből;
 *  - az alkalmazógomb `apply_measurement`-et küld a javasolt sávokkal, utána az állapotsor és az újabb mérés gombja;
 *  - fájlból betöltött mérésnél nincs gomb, és a simítás-felirat nem állít olyat, amit a fájl nem mond;
 *  - a pontlista „Ellenőrző pontok” csoportját (SNR, törlés megerősítéssel) és a visszavonás körös feliratát.
 * A fixtúra a motor `measurement_result` alakja (`measurement_session.hpp`, appendVerify / appendRefine).
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage, EqBandPayload, MeasurementResultMessage, RefineBand, RefineStopReason } from "@/ws/protocol";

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

import { bandResidualRmsDb, octaveBandEdges, refineRows, verifyTrend } from "@/dsp/verifyMath";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { planRoomRefine, ROOM_VERIFY_CAP, roomCurveSmoothing, useToolsStore } from "@/store/toolsStore";
import { MeasureInspector } from "@/views/measure/MeasureInspector";
import { MeasureStage } from "@/views/measure/MeasureStage";
import { useMeasureStore } from "@/views/measure/measureStore";
import { formatDb1 } from "@/views/measure/VerifyPanel";
import { clickAsync, loadI18nAndRo, q, resetMeasure } from "./measureHarness";

const tt = (key: string, vars?: Record<string, string | number>) => translate("hu", key, vars);
const f1 = (v: number, signed = false) => formatDb1(v, "hu", signed);

/** 1/24 oktávos rács 20 Hz-től kb. 1 kHz-ig (a motor rácsához hasonló sűrűség). */
const FREQS = Array.from({ length: 136 }, (_, i) => 20 * 2 ** (i / 24));
/**
 * Ismert görbe: a 63 Hz-es oktávban (44,5–89,1 Hz) pontosan 3 dB-lel a cél fölött; közvetlenül a határon kívül
 * (31,5–44,5 Hz és 89,1–126 Hz) 9 dB; máshol a célon. A helyes sávhatárral a 63 Hz-es sor 3,0 dB; tágabb (például
 * fc/2–2·fc) határral a 9 dB-es pontok is beleszámítanának.
 */
const [LO63, HI63] = [63 / Math.SQRT2, 63 * Math.SQRT2];
const MEASURED = FREQS.map((f) => (f >= LO63 && f <= HI63 ? 3 : (f >= 31.5 && f < LO63) || (f > HI63 && f <= 126) ? 9 : 0));
/** Az ellenőrző görbe: a 63 Hz-es oktávban 1 dB, máshol a célon. */
const VERIFIED = FREQS.map((f) => (f >= LO63 && f <= HI63 ? 1 : 0));

/** A lánc mostani sávjai (a motor a javaslatban ezek sorrendjét tartja, az újat a végére fűzi). */
const CUR: EqBandPayload[] = [
  { type: 1, mode: 0, slope: 0, freq: 63, gain: -5, q: 4.4, width: 4 },
  { type: 1, mode: 0, slope: 0, freq: 1000, gain: 3, q: 1, width: 4 },
  { type: 3, mode: 3, slope: 1, freq: 8000, gain: -2, q: 0.7, width: 2 },
];
const REFINE: RefineBand[] = [
  { type: 1, freq: 63, gainDb: -2, q: 4.4, mode: 0, slope: 0, width: 4 },
  { type: 1, freq: 1000, gainDb: 3, q: 1, mode: 0, slope: 0, width: 4 },
  { type: 3, freq: 8000, gainDb: -2, q: 0.7, mode: 3, slope: 1, width: 2 },
  { type: 1, freq: 160, gainDb: -3, q: 2, mode: 0, slope: 0, width: 4 },
];

function verifyResult(over: Partial<MeasurementResultMessage> = {}): MeasurementResultMessage {
  return {
    type: "measurement_result",
    channel: "both",
    snr_db: 42,
    peak_db: -12,
    recommended_preamp_db: -3,
    speaker_low_cutoff_hz: 40,
    point_count: 3,
    points: [1, 2, 3].map((id) => ({ id, snr_db: 42, peak_db: -12, has_ir: true })),
    freqs: FREQS,
    measured_dbs: MEASURED,
    target_dbs: FREQS.map(() => 0),
    bands: [{ type: 1, freq: 63, gainDb: -5, q: 4.4 }],
    delay_ms: 0,
    inverted: false,
    recomputed: true,
    verify: true,
    verify_point_count: 1,
    verify_points: [{ id: 7, snr_db: 38.5, peak_db: -14 }],
    verify_measured_dbs: VERIFIED,
    verify_residual_rms_db: 3.31,
    verify_before_residual_rms_db: 5.2,
    verify_residual_band_hz: [30, 500],
    verify_round: 1,
    refine_rms_db: 3.31,
    refine_damping: 0.6,
    refine_max_rounds: 3,
    refine_round: 2,
    refine_bands: REFINE,
    refine_preamp_db: -3,
    refine_predicted_rms_db: 1.51,
    refine_skipped_dips: [95.2],
    ...over,
  } as MeasurementResultMessage;
}

/** Leálláskor a motor nem küld kört és sávlistát (`appendRefine`). */
function stopped(reason: RefineStopReason): MeasurementResultMessage {
  const r = verifyResult({ refine_stop_reason: reason });
  delete r.refine_round;
  delete r.refine_bands;
  delete r.refine_predicted_rms_db;
  delete r.refine_skipped_dips;
  return r;
}

function setResult(res: MeasurementResultMessage, patch: Partial<ReturnType<typeof useToolsStore.getState>["room"]> = {}) {
  useToolsStore.setState((prev) => ({
    room: {
      ...prev.room,
      step: 3,
      channel: "both",
      result: res,
      resultAt: Date.now(),
      pointCount: res.point_count ?? 1,
      points: res.points ?? [],
      loadedFromFile: false,
      loadedSmoothing: null,
      smoothing: 6,
      verifyChannel: "both",
      eqMode: "both",
      refineUndo: [],
      refineAppliedRound: null,
      preApplySnapshot: null,
      applied: true,
      sweepRunning: false,
      ...patch,
    },
  }));
}

const INITIAL = { dsp: useDspStore.getState(), tools: useToolsStore.getState() };

beforeAll(loadI18nAndRo);

let container: HTMLDivElement;
let root: Root;

beforeEach(() => {
  sent.length = 0;
  useDspStore.setState(INITIAL.dsp, true);
  useToolsStore.setState(INITIAL.tools, true);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "tools", toolsPage: "measure" });
  useSystemStore.setState({ activeModal: null });
  useDspStore.setState((s) => ({
    caps: ["library", "room_analysis", "room_phase", ROOM_VERIFY_CAP],
    eqSplit: false,
    bands: CUR,
    bandsR: [],
    preamp: -4,
    modules: { ...s.modules, eq: true, limiter: true },
  }));
  resetMeasure("response");
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
});

const render = () => act(() => root.render(<MeasureInspector />));
const text = (id: string) => q(id)?.textContent ?? null;

describe("U3d: az „Ellenőrzés” rész megjelenése", () => {
  it("ellenőrző pont nélkül nincs „Ellenőrzés” rész; ellenőrző ponttal van, a kör a fejlécben", () => {
    setResult({ ...verifyResult(), verify_point_count: 0, verify_points: [] });
    render();
    expect(q("meas-sec-verify")).toBeNull();
    act(() => setResult(verifyResult()));
    expect(q("meas-sec-verify")).not.toBeNull();
    expect(text("meas-sec-verify-toggle")).toContain(tt("verify.sectionTitle"));
    expect(text("verify-round")).toBe("1. kör / legfeljebb 3");
  });

  it("eltérés a céltól: a motor RMS-e, a várható érték, az előző kör és a szórás", () => {
    setResult(verifyResult({ refine_prev_rms_db: 5.11, verify_point_count: 2, refine_spread_db: 0.8 }));
    render();
    expect(text("verify-rms-avg")).toContain("Nyers: 5,2 dB → most: 3,3 dB");
    expect(text("verify-predicted")).toBe("Várható a finomítás után: 1,5 dB");
    expect(text("verify-prev-round")).toBe("Az előző körhöz képest: −1,8 dB");
    expect(text("verify-spread")).toContain("0,8 dB");
  });

  it("csatornánként, ha a motor küldi (bal / jobb RMS)", () => {
    setResult(
      verifyResult({
        verify_residual_rms_left_db: 2.0,
        verify_before_residual_rms_left_db: 4.0,
        verify_residual_rms_right_db: 3.0,
        verify_before_residual_rms_right_db: 2.5,
      })
    );
    render();
    expect(q("verify-rms-avg")).toBeNull();
    expect(text("verify-rms-l")).toContain("Bal – nyers: 4,0 dB → most: 2,0 dB");
    expect(q("verify-trend-l")?.dataset.trend).toBe("better");
    expect(q("verify-trend-r")?.dataset.trend).toBe("worse");
    expect(text("verify-trend-r")).toBe("Romlott 0,5 dB-lel.");
    // K23: a két csatorna sora alatt a várható érték az együttes mostani értékkel áll
    expect(text("verify-predicted")).toBe("A két oldal együtt: most 3,3 dB, várható a finomítás után: 1,5 dB");
  });
});

describe("U3d: „javult / romlott” csak a két RMS összevetéséből", () => {
  it("kisebb mostani RMS → javult; nagyobb → romlott; kis különbség → nem változott", () => {
    expect(verifyTrend(5.2, 3.31)).toEqual({ kind: "better", d: expect.closeTo(1.89, 9) });
    expect(verifyTrend(2.0, 3.0)).toEqual({ kind: "worse", d: expect.closeTo(1.0, 9) });
    expect(verifyTrend(3.0, 3.02).kind).toBe("same");
  });

  it("a felirat a felületen is ezt mondja", () => {
    setResult(verifyResult());
    render();
    expect(q("verify-trend-avg")?.dataset.trend).toBe("better");
    expect(text("verify-trend-avg")).toBe("Javult 1,9 dB-lel.");
    act(() => setResult(verifyResult({ verify_before_residual_rms_db: 2.0, verify_residual_rms_db: 3.0 })));
    expect(q("verify-trend-avg")?.dataset.trend).toBe("worse");
    expect(text("verify-trend-avg")).toBe("Romlott 1,0 dB-lel.");
  });
});

describe("U3d: sávonkénti eltérés (a felület számolja)", () => {
  it("ismert görbén a 63 Hz-es oktáv pontosan 3,0 dB (előtte) és 1,0 dB (most)", () => {
    expect(octaveBandEdges(63)).toEqual([LO63, HI63]);
    expect(bandResidualRmsDb(FREQS, MEASURED, FREQS.map(() => 0), 63)).toBeCloseTo(3, 9);
    expect(bandResidualRmsDb(FREQS, VERIFIED, FREQS.map(() => 0), 63)).toBeCloseTo(1, 9);
    // A 31,5 Hz-es oktávban (22,3–44,5 Hz) a 9 dB-es pontok egy része: nem 0 és nem 9
    const b31 = bandResidualRmsDb(FREQS, MEASURED, FREQS.map(() => 0), 31.5)!;
    expect(b31).toBeGreaterThan(0);
    expect(b31).toBeLessThan(9);
    setResult(verifyResult());
    render();
    expect(text("verify-band-63-before")).toBe("3,0 dB");
    expect(text("verify-band-63-now")).toBe("1,0 dB");
    expect(text("verify-band-500-before")).toBe("0,0 dB");
  });

  it("a fejléc kimondja, hogy a felület számol, és melyik simítással", () => {
    setResult(verifyResult(), { smoothing: 6 });
    render();
    expect(text("verify-bands-title")).toBe(tt("verify.bandsTitle", { s: tt("verify.smoothOct", { d: 6 }) }));
  });
});

describe("U3d: leállási okok", () => {
  const cases: Array<[RefineStopReason, string]> = [
    ["no_improvement", "Az utolsó kör kevesebb mint 0,3 dB-t javított: további finomítás nem várható."],
    ["below_spread", "A maradék eltérés kisebb, mint a mérési helyek közti különbség: tovább finomítani nem érdemes."],
    ["max_rounds", "Ez volt a 3. kör: a finomítás itt véget ér."],
    ["nothing_to_refine", "A szabályok szerint nincs mit finomítani."],
    ["chain_changed", "Az ellenőrző pontok különböző beállítással készültek. Mérd újra az összes helyet a mostani beállítással."],
    ["channel_mismatch", "Az ellenőrző mérés csatornái nem illenek a korrekcióhoz (közös / csatornánkénti). Mérd mindkét csatornát."],
  ];
  it.each(cases)("%s: a gomb helyén a mondat", (reason, expected) => {
    setResult(stopped(reason));
    render();
    expect(q("verify-stop")?.dataset.reason).toBe(reason);
    expect(text("verify-stop")).toBe(expected);
    expect(q("btn-verify-apply")).toBeNull();
    expect(q("verify-proposal")).toBeNull();
    expect(q("verify-predicted")).toBeNull();
  });

  it("K23: javaslat nélkül is látszik, hány hely nincs ellenőrizve; teljes körnél nem", () => {
    setResult(stopped("max_rounds"));
    render();
    expect(text("verify-partial")).toBe("Még 2 helyet nem ellenőriztél; az eredmény eddig 1 helyből készült.");
    act(() => setResult({ ...stopped("no_improvement"), verify_point_count: 3 }));
    expect(q("verify-partial")).toBeNull();
  });
});

describe("U3d: javaslattáblázat és alkalmazás", () => {
  it("a sorok: régi → új, az új sáv „új” jelölést kap, a változatlanok összecsukva", async () => {
    const rows = refineRows(REFINE, CUR.map((b) => ({ type: b.type, freq: b.freq, gainDb: b.gain, q: b.q })));
    expect(rows.map((r) => r.changed)).toEqual([true, false, false, true]);
    expect(rows[3]!.cur).toBeNull();

    setResult(verifyResult());
    render();
    expect(text("verify-proposal-row-0")).toBe("63,0 Hz: −5,0 → −2,0 dB, Q 4,4 → 4,4");
    expect(q("verify-proposal-row-1")).toBeNull();
    expect(text("verify-proposal-new-3")).toBe("új");
    expect(text("verify-proposal-row-3")).toContain("160,0 Hz: −3,0 dB, Q 2,0");
    expect(text("verify-proposal-unchanged")).toBe("+2 változatlan sáv");
    await clickAsync(q("verify-proposal-unchanged"));
    expect(q("verify-proposal-row-1")?.dataset.changed).toBe("false");
    expect(q("verify-proposal-row-2")).not.toBeNull();
  });

  it("ha a javaslat a sáv frekvenciáját is elmozdítja, a sor a régi frekvenciát is kiírja", () => {
    const moved: RefineBand[] = [{ ...REFINE[0]!, freq: 66.2, gainDb: -5 }, ...REFINE.slice(1)];
    setResult(verifyResult({ refine_bands: moved }));
    render();
    expect(text("verify-proposal-row-0")).toBe("63,0 → 66,2 Hz: −5,0 → −5,0 dB, Q 4,4 → 4,4");
  });

  it("előerősítés (amit a gomb küld) és a mostani; az EQ-val nem javítható völgyek; „még N hely”", () => {
    setResult(verifyResult());
    render();
    const plan = planRoomRefine(useToolsStore.getState().room, useDspStore.getState())!;
    expect(text("verify-preamp")).toBe(`Előerősítés: ${f1(plan.preampDb)} dB (most −4,0 dB)`);
    expect(text("verify-skipped")).toBe("Ezeket a völgyeket EQ nem javítja (elhelyezéssel igen): 95 Hz.");
    expect(text("verify-partial")).toBe("Még 2 helyet nem ellenőriztél; a javaslat eddig 1 helyből készült.");
  });

  it("az alkalmazógomb `apply_measurement`-et küld a javasolt sávokkal; utána állapotsor és újabb mérés gomb", async () => {
    setResult(verifyResult());
    render();
    expect(text("btn-verify-apply")).toBe("Finomítás alkalmazása (2. kör)");
    await clickAsync(q("btn-verify-apply"));
    const apply = sent.filter((m) => m.type === "apply_measurement");
    expect(apply).toHaveLength(1);
    expect(apply[0]).toMatchObject({ type: "apply_measurement", channel: "both", split: false, bands: REFINE });
    expect(q("btn-verify-apply")).toBeNull();
    expect(text("verify-applied")).toContain(tt("verify.applied"));
    await clickAsync(q("btn-verify-again"));
    expect(useToolsStore.getState().room.verifyMode).toBe(true);
    expect(useSystemStore.getState().activeModal).toBe("roomCorrection");
  });

  it("alkalmazás után (a lánc már a javaslat) a táblázat a kör előtti láncot veti össze, nem „minden változatlan”", async () => {
    setResult(verifyResult());
    render();
    await clickAsync(q("btn-verify-apply"));
    // A motor visszaküldi az új láncot (élőben a `state`): a dsp tároló sávjai már a javasoltak
    act(() =>
      useDspStore.setState({
        bands: REFINE.map((b) => ({ type: b.type, mode: b.mode, slope: b.slope, freq: b.freq, gain: b.gainDb, q: b.q, width: b.width })),
        preamp: -3,
      })
    );
    expect(text("verify-proposal-row-0")).toBe("63,0 Hz: −5,0 → −2,0 dB, Q 4,4 → 4,4");
    expect(text("verify-proposal-new-3")).toBe("új");
    expect(text("verify-proposal-unchanged")).toBe("+2 változatlan sáv");
    expect(text("verify-preamp")).toMatch(/\(előtte −4,0 dB\)$/);
    expect(q("verify-applied")).not.toBeNull();
  });

  it("a visszavonás a felület EQ-ját is a kör előtti láncra állítja (a motor a `set_eq`-et nem tükrözi vissza)", async () => {
    setResult(verifyResult());
    render();
    await clickAsync(q("btn-verify-apply"));
    act(() =>
      useDspStore.setState({
        bands: REFINE.map((b) => ({ type: b.type, mode: b.mode, slope: b.slope, freq: b.freq, gain: b.gainDb, q: b.q, width: b.width })),
        preamp: -3,
      })
    );
    expect(text("btn-room-undo")).toBe("Visszavonás (vissza a(z) 1. körre)");
    await clickAsync(q("btn-room-undo"));
    const setEq = sent.filter((m) => m.type === "set_eq");
    expect(setEq.at(-1)).toMatchObject({ type: "set_eq", bands: CUR, preamp: -4 });
    expect(useDspStore.getState().bands).toEqual(CUR);
    expect(useDspStore.getState().preamp).toBe(-4);
    // A táblázat újra a mostani (visszavont) láncot veti össze: a 63 Hz-es sor ismét változik
    expect(text("verify-proposal-row-0")).toBe("63,0 Hz: −5,0 → −2,0 dB, Q 4,4 → 4,4");
    expect(q("btn-verify-apply")).not.toBeNull();
  });

  it("a visszavonás felirata a kört mondja", () => {
    setResult(verifyResult(), {
      refineUndo: [{ snapshot: useToolsStore.getState().room.preApplySnapshot as never, round: 2 }],
    });
    render();
    expect(text("btn-room-undo")).toBe("Visszavonás (vissza a(z) 2. körre)");
  });
});

describe("U3d: fájlból betöltött mérés", () => {
  it("nincs alkalmazógomb, „fájlból” jelölés; a simítás a fájlból, ha benne van", () => {
    useToolsStore.getState().loadSavedMeasurement(verifyResult(), "both", 3);
    render();
    expect(q("btn-verify-apply")).toBeNull();
    expect(text("verify-from-file")).toBe("fájlból");
    expect(q("verify-file-no-apply")).not.toBeNull();
    expect(text("verify-bands-title")).toContain(tt("verify.smoothOct", { d: 3 }));
    expect(roomCurveSmoothing(useToolsStore.getState().room)).toBe(3);
  });

  it("régi fájl (simítás nélkül): a felirat nem állít simítást, és a mostani beállítást sem mondja", () => {
    useToolsStore.setState((prev) => ({ room: { ...prev.room, smoothing: 12 } }));
    useToolsStore.getState().loadSavedMeasurement(verifyResult(), "both");
    render();
    expect(roomCurveSmoothing(useToolsStore.getState().room)).toBeNull();
    expect(text("verify-bands-title")).toContain(tt("verify.smoothUnknown"));
    expect(text("verify-bands-title")).not.toContain(tt("verify.smoothOct", { d: 12 }));
  });
});

describe("U4: a zárolt simításválasztó a görbék tényleges simítását mutatja", () => {
  const pressed = () =>
    [...document.querySelectorAll<HTMLElement>('[data-testid^="meas-smooth-"][aria-pressed="true"]')].map((b) => b.dataset.testid);
  it("fájlból 1/6 simítással: az 1/6 gomb kiválasztva (a megjelenítési beállítás „Változó”)", () => {
    useMeasureStore.setState({ displaySmoothing: "var" });
    useToolsStore.getState().loadSavedMeasurement(verifyResult(), "both", 6);
    act(() => root.render(<MeasureStage />));
    expect(pressed()).toEqual(["meas-smooth-6"]);
    expect(q("meas-smooth-reason")?.textContent).toBe(tt("verify.smoothFixed", { s: tt("verify.smoothOct", { d: 6 }) }));
  });
  it("régi fájl (simítás nélkül): egyik gomb sincs kiválasztva", () => {
    useMeasureStore.setState({ displaySmoothing: "var" });
    useToolsStore.getState().loadSavedMeasurement(verifyResult(), "both");
    act(() => root.render(<MeasureStage />));
    expect(pressed()).toEqual([]);
    expect(q("meas-smooth-reason")?.textContent).toContain(tt("verify.smoothUnknown"));
  });
});

describe("U3d: pontlista – ellenőrző pontok", () => {
  it("külön csoport SNR-rel; a törlés megerősítést kér, és csak az küldi a törlést", async () => {
    setResult(verifyResult());
    render();
    expect(text("meas-verify-points")).toContain("Ellenőrző pontok (1. kör)");
    expect(text("meas-verify-point-7")).toContain("SNR 39 dB");
    await clickAsync(q("meas-verify-delete-7"));
    expect(sent.some((m) => m.type === "measurement_delete_point")).toBe(false);
    const dlg = document.querySelector('[role="alertdialog"]') as HTMLElement;
    expect(dlg?.textContent).toContain(tt("verify.deleteTitle", { n: 1 }));
    const confirm = [...dlg.querySelectorAll("button")].find((b) => b.textContent === tt("meas.deleteConfirm"))!;
    await clickAsync(confirm);
    expect(sent.at(-1)).toMatchObject({ type: "measurement_delete_point", point_id: 7 });
  });
});
