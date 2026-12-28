/**
 * G4-1 (asztali újradizájn): az Eszközök nyitólapja, a Mérés három oldala (Eredmény, Elemzés, Szobarajz), az Eredmény
 * oldal (lépéssor, Előtte / Utána, meghallgatás, átlagos eltérés), és a motor szűrőgörbéje (`ir_curve`) a Hangzás
 * várható görbéjéhez. A valódi komponensek és tárolók futnak; a motornak küldött üzeneteket a teszt elfogja.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { MeasurementResultMessage } from "@/ws/protocol";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const sent: Array<{ type: string }> = [];
vi.mock("@/ws/session", async (orig) => {
  const real = await orig<typeof import("@/ws/session")>();
  return {
    ...real,
    sendEngineMessage: (m: { type: string }) => {
      sent.push(m);
      return true;
    },
    sendEngineBinary: () => true,
  };
});

import { makeLogGrid } from "@/dsp/headphoneTarget";
import type { DecodedIr } from "@/dsp/irBinary";
import { engineIrCurveOnGrid, parseEngineIrCurve } from "@/dsp/irResponse";
import {
  buildRoomResultView,
  meanDeviationDb,
  resultSides,
  roomPlanMeasured,
  sideDeviation,
} from "@/dsp/roomResultView";
import { useAppStore } from "@/store/appStore";
import {
  engineIrCurveIfLive,
  holdIrForProfile,
  IR_CURVE_CAP,
  IR_CURVE_REPLY_MS,
  IR_CURVE_SETTLE_MS,
  liveFilterResponse,
  useDspStore,
} from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { buildToolsViewSlots } from "@/views/ToolsView";
import { MeasureStage } from "@/views/measure/MeasureStage";
import { useMeasureStore } from "@/views/measure/measureStore";
import { openMeasureView } from "@/views/measure/navigation";
import { commonRange, fmtDb } from "@/views/measure/ResultPage";
import { RoomPlanPage } from "@/views/measure/RoomPlanPage";
import { MeasureToolbar } from "@/views/measure/MeasureToolbar";
import { isSeriesHidden, useChartPrefs } from "@/components/chart/chartPrefs";
import { click, loadI18nAndRo, q, resetMeasure } from "./measureHarness";

const INITIAL_TOOLS = useToolsStore.getState();
const INITIAL_DSP = useDspStore.getState();
const FREQS = makeLogGrid(20, 20000, 12);

/** Kitalált mérés: a bal oldal 60 Hz körül +8 dB-es csúccsal, a jobb sima; a cél 0 dB. */
function lrResult(over: Partial<MeasurementResultMessage> = {}): MeasurementResultMessage {
  const bump = (f: number) => 8 * Math.exp(-Math.pow(Math.log2(f / 60), 2) * 4);
  const left = FREQS.map((f) => bump(f));
  const right = FREQS.map(() => 1);
  return {
    type: "measurement_result",
    channel: "both",
    snr_db: 40,
    peak_db: -10,
    recommended_preamp_db: 0,
    speaker_low_cutoff_hz: 40,
    point_count: 1,
    points: [{ id: 1, snr_db: 40, peak_db: -10, has_ir: true, mic_id: "{0.0.1.00000000}.mic" }],
    freqs: FREQS,
    measured_dbs: FREQS.map((_, i) => (left[i]! + right[i]!) / 2),
    measured_left_dbs: left,
    measured_right_dbs: right,
    target_dbs: FREQS.map(() => 0),
    bands: [{ type: 0, freq: 60, gainDb: -4, q: 2 }],
    bands_left: [{ type: 0, freq: 60, gainDb: -8, q: 2 }],
    bands_right: [],
    ...over,
  } as MeasurementResultMessage;
}

/** A Mérés nézet fejlécsora (lépések, oldalválasztó) és színpada együtt, ahogy az alkalmazásban. */
const View = () => (
  <>
    <MeasureToolbar />
    <MeasureStage />
  </>
);

let container: HTMLDivElement;
let root: Root;

beforeAll(() => loadI18nAndRo());

beforeEach(() => {
  localStorage.clear();
  sent.length = 0;
  useDspStore.setState(INITIAL_DSP, true);
  useToolsStore.setState(INITIAL_TOOLS, true);
  resetMeasure();
  useMeasureStore.setState({ page: "analysis" });
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "tools", toolsPage: "cards" });
  holdIrForProfile(null);
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
});

const load = (r: MeasurementResultMessage) => act(() => useToolsStore.getState().loadSavedMeasurement(r));
const setRoom = (over: Record<string, unknown>) =>
  act(() => useToolsStore.setState({ room: { ...useToolsStore.getState().room, ...over } as never }));

describe("G4-1: az Eredmény oldal számai", () => {
  it("oldalanként külön görbe, osztott módban az oldal saját szűrőivel", () => {
    const view = buildRoomResultView(lrResult(), true)!;
    expect(resultSides(view)).toEqual(["left", "right", "both"]);
    const at60 = FREQS.findIndex((f) => f >= 60);
    const at10k = FREQS.findIndex((f) => f >= 10000);
    // A bal oldalon a szűrő visszaveszi a csúcsot; messze a szűrőtől nem változik semmi
    expect(view.left!.after[at60]!).toBeLessThan(view.left!.before[at60]! - 4);
    expect(view.left!.after[at10k]!).toBeCloseTo(view.left!.before[at10k]!, 2);
    // A jobb oldalnak nincs szűrője: az Utána egyezik az Előttével
    expect(view.right!.after).toEqual(view.right!.before);
    // Közös módban mindkét oldal a közös szűrőt kapja
    const common = buildRoomResultView(lrResult(), false)!;
    expect(common.right!.after[at60]!).toBeLessThan(common.right!.before[at60]! - 2);
  });

  it("átlagos eltérés a céltól: kézzel kiszámolható példán, a sávon kívüli pontok nélkül", () => {
    const f = [10, 50, 100, 1000, 18000];
    expect(meanDeviationDb(f, [9, 2, -4, 0, 9], [0, 0, 0, 0, 0], 40, 16000)).toBeCloseTo(2, 6);
    expect(meanDeviationDb(f, [1, 1, 1, 1, 1], [0, 0, 0, 0, 0], 2000, 3000)).toBeNull();
    const view = buildRoomResultView(lrResult(), true)!;
    const left = sideDeviation(view, "left")!;
    const right = sideDeviation(view, "right")!;
    const both = sideDeviation(view, "both")!;
    expect(left.after).toBeLessThan(left.before);
    expect(right.before).toBeCloseTo(1, 6);
    expect(right.after).toBeCloseTo(1, 6);
    expect(both.before).toBeCloseTo((left.before + right.before) / 2, 6);
  });

  it("egy oldalas mérésnél nincs oldalválasztó, és a két grafikon skálája közös", () => {
    const one = buildRoomResultView(lrResult({ channel: "left", measured_left_dbs: undefined, measured_right_dbs: undefined }), true)!;
    expect(resultSides(one)).toEqual([]);
    expect(one.single).not.toBeNull();
    const [lo, hi] = commonRange(buildRoomResultView(lrResult(), true)!);
    expect(Math.abs(lo % 5)).toBe(0);
    expect(hi - lo).toBeGreaterThanOrEqual(20);
    expect(lo).toBeLessThanOrEqual(-2);
    expect(hi).toBeGreaterThanOrEqual(10);
  });

  it("hibás mérési adatból nem készül oldal (nincs kitalált görbe)", () => {
    expect(buildRoomResultView(lrResult({ target_dbs: [0, 0] }), true)).toBeNull();
    expect(buildRoomResultView(lrResult({ freqs: [100] }), true)).toBeNull();
  });
});

describe("G4-1: a Mérés oldalai", () => {
  it("az Eszközök kártyájáról az Eredmény nyílik, megadott nézettel az Elemzés", () => {
    act(() => openMeasureView());
    expect(useMeasureStore.getState().page).toBe("result");
    expect(useAppStore.getState().toolsPage).toBe("measure");
    act(() => openMeasureView("response"));
    expect(useMeasureStore.getState().page).toBe("analysis");
    // A mérés ablaka („Eredmény megnézése”, mérés betöltése) az Eredmény oldalra visz, a nézet előre kiválasztva
    act(() => openMeasureView("response", 3, "result"));
    expect(useMeasureStore.getState().page).toBe("result");
    expect(useMeasureStore.getState().view).toBe("response");
    expect(useMeasureStore.getState().selectedPointId).toBe(3);
  });

  it("az Elemzés oldal a meglévő színpad; a fülekkel az Eredmény és a Szobarajz elérhető", () => {
    load(lrResult());
    act(() => root.render(<View />));
    expect(q("meas-stage")).not.toBeNull();
    expect(q("btn-meas-page-analysis")!.getAttribute("aria-pressed")).toBe("true");
    click(q("btn-meas-page-result"));
    expect(q("meas-stage")).toBeNull();
    expect(q("res-page")).not.toBeNull();
    click(q("btn-meas-page-plan"));
    expect(q("meas-plan")).not.toBeNull();
    expect(q("meas-plan-note")!.textContent).toContain("tárolt mérés");
  });

  it("Eredmény: lépéssor a tényleges állapottal, a korrekció ára, oldalválasztó, eltérés", () => {
    load(lrResult());
    setRoom({ eqMode: "split" });
    act(() => useMeasureStore.setState({ page: "result" }));
    act(() => root.render(<View />));
    expect(q("res-step-measure")!.hasAttribute("data-done")).toBe(true);
    expect(q("res-step-correct")!.hasAttribute("data-done")).toBe(false);
    expect(q("res-step-correct")!.textContent).toContain("még nincs alkalmazva");
    expect(q("res-step-verify")!.textContent).toContain("még nincs visszamérve");
    expect(q("res-cost")!.textContent).toMatch(/A korrekció (ára: \d+,\d dB hangerő|nem csökkenti a hangerőt)/);
    // A magyarázat az állapothoz tartozik: ha nincs ára, nem állítja, hogy halkabb a lejátszás
    const cost = q("res-cost")!.textContent!;
    expect(cost.includes(cost.includes("nem csökkenti") ? "csak vágnak" : "ennyivel halkabb")).toBe(true);
    expect(cost.includes("csak vágnak") && cost.includes("ennyivel halkabb")).toBe(false);
    expect(q("res-before-canvas")).not.toBeNull();
    expect(q("res-after-canvas")).not.toBeNull();
    // A színeket a közös jelmagyarázat mondja meg; a megjegyzés csak a közös skálát állítja
    expect(q("res-scale-note")!.textContent).toBe("A két grafikon függőleges skálája azonos.");
    expect(q("res-page")!.textContent).not.toContain("Kék vonal");
    const both = q("res-deviation")!.textContent;
    click(q("btn-res-side-right"));
    expect(q("btn-res-side-right")!.getAttribute("aria-pressed")).toBe("true");
    expect(q("res-scale-note")).not.toBeNull();
    expect(q("res-deviation")!.textContent).toContain("1,0 dB");
    expect(q("res-deviation")!.textContent).not.toBe(both);
    expect(q("res-simple-filters")!.textContent).toContain("szűrő bekapcsolva");
    // G4-1c: a fő szám fent áll, a hangerő-ár mellett (nem a kártyában), és a két grafikonnak egy közös sora van
    expect(q("res-deviation")!.closest(".aq-res-top")).not.toBeNull();
    expect(q("res-card-simple")!.contains(q("res-deviation"))).toBe(false);
    for (const part of ["before", "after"]) {
      expect(q(`res-${part}-canvas-table-toggle`)).toBeNull();
      expect(q(`res-${part}-canvas-export`)).toBeNull();
      expect(q(`res-${part}-canvas-legend`)).toBeNull();
    }
    expect(container.querySelectorAll('[data-testid="res-tools"]').length).toBe(1);
    expect(q("res-page")!.textContent).not.toContain("1/48");
    expect(q("res-cursor")!.textContent).toContain("1,00 kHz");
    // Közös jelmagyarázat: a görbe kapcsolója a saját grafikonjára hat, a célé mindkettőre
    const hiddenNow = () => useChartPrefs.getState().hidden;
    click(q("res-legend-target"));
    expect(isSeriesHidden(hiddenNow(), "res-before-canvas", "target")).toBe(true);
    expect(isSeriesHidden(hiddenNow(), "res-after-canvas", "target")).toBe(true);
    click(q("res-legend-target"));
    expect(isSeriesHidden(hiddenNow(), "res-after-canvas", "target")).toBe(false);
    click(q("res-legend-after-r"));
    expect(isSeriesHidden(hiddenNow(), "res-after-canvas", "after-r")).toBe(true);
    expect(isSeriesHidden(hiddenNow(), "res-before-canvas", "before-r")).toBe(false);
    click(q("res-legend-after-r"));
    // Közös eszközsor: a Táblázat mindkét grafikont váltja, a Kép a megnevezett grafikon képablakát nyitja
    click(q("btn-res-table"));
    expect(q("res-before-canvas-table")).not.toBeNull();
    expect(q("res-after-canvas-table")).not.toBeNull();
    click(q("btn-res-table"));
    expect(q("res-before-canvas-table")).toBeNull();
    expect(q("btn-res-export")).not.toBeNull();
    expect(q("btn-res-image-before")!.textContent).toBe("Kép: Előtte");
    expect(q("btn-res-image-after")!.textContent).toBe("Kép: Utána (számított)");    // A tizedesjel a felület nyelve szerinti: magyarul vessző, angolul pont
    expect(fmtDb(4.25, "hu")).toBe("4,3");
    expect(fmtDb(4.25, "en")).toBe("4.3");
    act(() => useAppStore.setState({ lang: "en" }));
    expect(q("res-deviation")!.textContent).toContain("1.0 dB");
    expect(q("res-deviation")!.textContent).not.toContain("1,0 dB");
  });

  it("G4-1c: az elemző fülek csak az Elemzés oldalon látszanak", () => {
    load(lrResult());
    act(() => useMeasureStore.setState({ page: "analysis" }));
    act(() => root.render(<View />));
    expect(q("meas-views") ?? q("meas-view-select")).not.toBeNull();
    for (const page of ["result", "plan"] as const) {
      act(() => useMeasureStore.setState({ page }));
      expect(q("meas-views")).toBeNull();
      expect(q("meas-view-select")).toBeNull();
      expect(q("meas-back")).not.toBeNull();
    }
    act(() => useMeasureStore.setState({ page: "analysis" }));
    expect(q("meas-views") ?? q("meas-view-select")).not.toBeNull();
  });

  it("a lépés gombja a mérés ablakának megfelelő lépését nyitja; kapcsolat nélkül le van tiltva, okkal", () => {    load(lrResult());
    act(() => useMeasureStore.setState({ page: "result" }));
    act(() => root.render(<View />));
    click(q("btn-res-step-level"));
    expect(useToolsStore.getState().room.step).toBe(2);
    expect(useToolsStore.getState().room.verifyMode).toBe(false);
    expect(useSystemStore.getState().activeModal).toBe("roomCorrection");
    act(() => useAppStore.setState({ connectionPhase: "reconnecting" as never }));
    const btn = q("btn-res-step-mic") as HTMLButtonElement;
    expect(btn.disabled).toBe(true);
    expect(btn.title).toContain("nincs kapcsolat");
  });

  it("meghallgatás: alkalmazás előtt le van tiltva és megmondja, miért; utána vált az eredeti és a korrigált között", () => {
    load(lrResult());
    act(() => useMeasureStore.setState({ page: "result" }));
    act(() => root.render(<View />));
    expect(q("btn-res-listen-original")!.getAttribute("aria-disabled")).toBe("true");
    expect(q("res-listen-note")!.textContent).toContain("előbb alkalmazd");
    setRoom({ applied: true, abOriginal: false });
    expect(q("btn-res-listen-corrected")!.getAttribute("aria-pressed")).toBe("true");
    click(q("btn-res-listen-original"));
    expect(useToolsStore.getState().room.abOriginal).toBe(true);
    expect(q("btn-res-listen-original")!.getAttribute("aria-pressed")).toBe("true");
    // Ugyanarra az állásra kattintva nem vált vissza
    click(q("btn-res-listen-original"));
    expect(useToolsStore.getState().room.abOriginal).toBe(true);
    click(q("btn-res-listen-corrected"));
    expect(useToolsStore.getState().room.abOriginal).toBe(false);
  });

  it("mérés nélkül az Eredmény oldal ezt mondja, és a lépéssor ott van", () => {
    act(() => useMeasureStore.setState({ page: "result" }));
    act(() => root.render(<View />));
    expect(q("res-empty")!.textContent).toContain("Még nincs mérés");
    expect(q("btn-res-step-mic")).not.toBeNull();
  });
});

describe("G4-1: szobarajz a Mérés nézetben", () => {
  it("a tárolt mérés görbéi oldalanként kerülnek a rajzra", () => {
    const labels = { left: "B", right: "J", both: "M" };
    const m = roomPlanMeasured(lrResult(), labels)!;
    expect(Object.keys(m).sort()).toEqual(["both", "left", "right"]);
    expect(m.left!.label).toBe("B");
    expect(m.left!.db.length).toBe(FREQS.length);
    const onlyRight = roomPlanMeasured(lrResult({ channel: "right", measured_left_dbs: undefined, measured_right_dbs: undefined }), labels)!;
    expect(Object.keys(onlyRight)).toEqual(["right"]);
    expect(roomPlanMeasured(lrResult({ freqs: [100] }), labels)).toBeUndefined();
  });

  it("telefonos mérés nem kerül a rajzra, és a felirat megmondja", () => {
    load(lrResult({ points: [{ id: 1, snr_db: 30, peak_db: -12, has_ir: true, mic_id: "remote:phone:usb-1" }] }));
    act(() => root.render(<RoomPlanPage t={(k) => k} />));
    expect(q("meas-plan-note")!.textContent).toBe("res.plan.phone");
  });
});

describe("G4-1: az Eszközök nyitólapja", () => {
  it("a szobamérés kártyája megmondja, hol tart a mérés, és van „Új mérés” gomb", () => {
    act(() => root.render(<>{buildToolsViewSlots("cards").stage}</>));
    expect(q("tool-room-state")!.textContent).toBe("Még nincs mérés.");
    expect(q("btn-tool-room")!.textContent).toContain("Mérés megnyitása");
    load(lrResult());
    expect(q("tool-room-state")!.textContent).toContain("A korrekció még nincs alkalmazva.");
    expect(q("btn-tool-room")!.textContent).toContain("Eredmény megnyitása");
    setRoom({ applied: true });
    expect(q("tool-room-state")!.textContent).toContain("A korrekció alkalmazva.");
    click(q("btn-tool-room-new"));
    expect(useToolsStore.getState().room.step).toBe(1);
    expect(useSystemStore.getState().activeModal).toBe("roomCorrection");
    click(q("btn-tool-room"));
    expect(useMeasureStore.getState().page).toBe("result");
  });
});

describe("G4-1: a motor szűrőgörbéje (ir_curve)", () => {
  const meta = { name: "szoba.wav", sr: 48000, channels: 2, frames: 4096 };
  const msg = {
    type: "ir_curve",
    name: "szoba.wav",
    sr: 48000,
    channels: 2,
    freqs: [20, 200, 2000, 20000],
    left_dbs: [-6, 0, 0, 2],
    right_dbs: [-2, 0, 0, 0],
  };

  it("a válasz ellenőrzése: hibás adatból nem lesz görbe", () => {
    expect(parseEngineIrCurve(msg)).not.toBeNull();
    expect(parseEngineIrCurve({ ...msg, left_dbs: [0, 0, 0] })).toBeNull();
    expect(parseEngineIrCurve({ ...msg, freqs: [20, 20, 2000, 20000] })).toBeNull();
    expect(parseEngineIrCurve({ ...msg, right_dbs: [0, 0, 0, Number.NaN] })).toBeNull();
    expect(parseEngineIrCurve({ ...msg, name: 5 })).toBeNull();
    expect(parseEngineIrCurve(null)).toBeNull();
  });

  it("a görbe a kért rácson: a pontokon pontos, köztük a frekvencia logaritmusa szerint közelít", () => {
    const c = parseEngineIrCurve(msg)!;
    const l = engineIrCurveOnGrid(c, "L", [10, 20, 63.2456, 200, 30000]);
    expect(l.db[0]).toBeCloseTo(-6, 6);
    expect(l.db[1]).toBeCloseTo(-6, 6);
    expect(l.db[2]).toBeCloseTo(-3, 3);
    expect(l.db[3]).toBeCloseTo(0, 6);
    expect(l.db[4]).toBeCloseTo(2, 6);
    expect(engineIrCurveOnGrid(c, "both", [20]).db[0]).toBeCloseTo(-4, 6);
  });

  it("ha a motor görbéje megvan és a mostani szűrőhöz tartozik, az számít; más szűrőé nem", () => {
    const c = parseEngineIrCurve(msg)!;
    expect(engineIrCurveIfLive(meta, c)).toBe(c);
    expect(engineIrCurveIfLive({ ...meta, name: "masik.wav" }, c)).toBeNull();
    expect(engineIrCurveIfLive({ ...meta, sr: 44100 }, c)).toBeNull();
    // Az `sr` a szűrőfájl mintavétele (mint a state.ir.sr), nem a kimeneté: ha a kimenet 96 kHz-en megy, a 48 kHz-es
    // szűrő görbéje ugyanúgy érvényes
    act(() => useAppStore.setState({ sampleRate: 96000 }));
    expect(engineIrCurveIfLive(meta, c)).toBe(c);
    expect(liveFilterResponse(true, meta, c, "L")!([20])!.db[0]).toBeCloseTo(-6, 6);
    expect(liveFilterResponse(true, meta, c, "R")!([20])!.db[0]).toBeCloseTo(-2, 6);
    expect(liveFilterResponse(false, meta, c, "R")).toBeNull();
    expect(liveFilterResponse(true, meta, null, "R")).toBeNull();
    // A felületen lévő minták csak akkor számítanak, ha a motor nem küldött görbét
    const imp = new Float32Array(4096);
    imp[0] = 0.5;
    const held: DecodedIr = { name: "szoba.wav", sr: 48000, channels: [imp, imp], frames: 4096 };
    holdIrForProfile(held);
    expect(liveFilterResponse(true, meta, null, "L")!([1000])!.db[0]).toBeCloseTo(-6.02, 1);
    expect(liveFilterResponse(true, meta, c, "L")!([200])!.db[0]).toBeCloseTo(0, 6);
  });

  it("a felület szűrőnként egyszer kéri a görbét, és csak ha a motor tudja", () => {
    const base = { hasEngineState: true, modules: { ...useDspStore.getState().modules, convolver: true }, ir: meta as never };
    act(() => useDspStore.setState({ ...base, caps: [] }));
    expect(sent.filter((m) => m.type === "ir_curve_get").length).toBe(0);
    act(() => useDspStore.setState({ caps: [IR_CURVE_CAP] }));
    act(() => useDspStore.setState({ preamp: -1 }));
    expect(sent.filter((m) => m.type === "ir_curve_get").length).toBe(1);
    act(() => useDspStore.getState().ingestServerMessage(msg as never));
    expect(useDspStore.getState().irCurve?.left_dbs).toEqual([-6, 0, 0, 2]);
    // Másik szűrő: új kérés
    act(() => useDspStore.setState({ ir: { ...meta, name: "masik.wav" } as never }));
    expect(sent.filter((m) => m.type === "ir_curve_get").length).toBe(2);
  });

  it("a görbét újra kéri, ha változik a kimenet rátája, a Convolver szélessége vagy automatikus szintje: mindegyikre pontosan egyszer", () => {
    vi.useFakeTimers();
    try {
      const gets = () => sent.filter((m) => m.type === "ir_curve_get").length;
      act(() => useAppStore.setState({ sampleRate: 48000 }));
      act(() =>
        useDspStore.setState({
          hasEngineState: true,
          caps: [IR_CURVE_CAP],
          modules: { ...useDspStore.getState().modules, convolver: true },
          convolver: { ...useDspStore.getState().convolver, irWidth: 100, autogain: true },
          ir: { ...meta, name: "harmadik.wav" } as never,
        })
      );
      const start = gets();
      act(() => useDspStore.getState().ingestServerMessage({ ...msg, name: "harmadik.wav" } as never));
      expect(useDspStore.getState().irCurveStale).toBe(false);

      // 1. A kimenet rátája: a régi görbe megmarad „frissítés” jelöléssel, a kérés a nyugalom után megy ki, egyszer
      act(() => useAppStore.setState({ sampleRate: 96000 }));
      expect(gets()).toBe(start);
      expect(useDspStore.getState().irCurveStale).toBe(true);
      expect(useDspStore.getState().irCurve?.name).toBe("harmadik.wav");
      act(() => void vi.advanceTimersByTime(IR_CURVE_SETTLE_MS + 10));
      expect(gets()).toBe(start + 1);
      act(() => void vi.advanceTimersByTime(5000));
      expect(gets()).toBe(start + 1);
      act(() => useDspStore.getState().ingestServerMessage({ ...msg, name: "harmadik.wav" } as never));
      expect(useDspStore.getState().irCurveStale).toBe(false);

      // 2. A szélesség csúszkája: húzás közben nincs kérés, csak a végén egy
      for (const w of [95, 90, 80, 70]) {
        act(() => useDspStore.setState({ convolver: { ...useDspStore.getState().convolver, irWidth: w } }));
        act(() => void vi.advanceTimersByTime(IR_CURVE_SETTLE_MS / 4));
      }
      expect(gets()).toBe(start + 1);
      expect(useDspStore.getState().irCurveStale).toBe(true);
      act(() => void vi.advanceTimersByTime(IR_CURVE_SETTLE_MS + 10));
      expect(gets()).toBe(start + 2);
      act(() => useDspStore.getState().ingestServerMessage({ ...msg, name: "harmadik.wav" } as never));

      // 3. Az automatikus szint kapcsolója
      act(() => useDspStore.setState({ convolver: { ...useDspStore.getState().convolver, autogain: false } }));
      act(() => void vi.advanceTimersByTime(IR_CURVE_SETTLE_MS + 10));
      expect(gets()).toBe(start + 3);
      act(() => useDspStore.getState().ingestServerMessage({ ...msg, name: "harmadik.wav" } as never));

      // Ha a beállítás a nyugalom előtt visszaáll, nincs kérés, és a jelölés is eltűnik
      act(() => useDspStore.setState({ convolver: { ...useDspStore.getState().convolver, irWidth: 60 } }));
      expect(useDspStore.getState().irCurveStale).toBe(true);
      act(() => useDspStore.setState({ convolver: { ...useDspStore.getState().convolver, irWidth: 70 } }));
      expect(useDspStore.getState().irCurveStale).toBe(false);
      act(() => void vi.advanceTimersByTime(5000));
      expect(gets()).toBe(start + 3);
      // Más, a görbét nem érintő változás nem kér
      act(() => useDspStore.setState({ preamp: -2 }));
      act(() => void vi.advanceTimersByTime(5000));
      expect(gets()).toBe(start + 3);

      // Időkorlát: ha az újrakérésre nem jön válasz, a jelölés „a görbe a korábbi beállításé” lesz; a válasz törli
      act(() => useDspStore.setState({ convolver: { ...useDspStore.getState().convolver, irWidth: 50 } }));
      act(() => void vi.advanceTimersByTime(IR_CURVE_SETTLE_MS + 10));
      expect(gets()).toBe(start + 4);
      expect(useDspStore.getState().irCurveStale).toBe(true);
      expect(useDspStore.getState().irCurveOutdated).toBe(false);
      act(() => void vi.advanceTimersByTime(IR_CURVE_REPLY_MS - 100));
      expect(useDspStore.getState().irCurveOutdated).toBe(false);
      act(() => void vi.advanceTimersByTime(200));
      expect(useDspStore.getState().irCurveOutdated).toBe(true);
      expect(useDspStore.getState().irCurve?.name).toBe("harmadik.wav");
      expect(gets()).toBe(start + 4);
      act(() => useDspStore.getState().ingestServerMessage({ ...msg, name: "harmadik.wav" } as never));
      expect(useDspStore.getState().irCurveStale).toBe(false);
      expect(useDspStore.getState().irCurveOutdated).toBe(false);    } finally {
      vi.useRealTimers();
    }
  });
});
