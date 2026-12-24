/**
 * F4: az Eszközök › Mérés nézet keskeny és telefonos elrendezése, és az F3 nyitott pontjai (a valódi komponensekkel).
 * Ellenőrzi: mérés közbeni bezárás megerősítést kér, a „Mégse” a mérést futtatja tovább, a megerősítés leállítja;
 * az inspektor összegzése csak pontos számot ír (elemezhető pontok); 1024 px alatt a két szint egy lenyílóba kerül;
 * telefonon megjelenik az alsó fiók nyitógombja, és a fiók nyitása a megosztott állapotot kapcsolja.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage, MeasurementResultMessage } from "@/ws/protocol";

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

import { RoomCorrectionDialog } from "@/components/dialogs/RoomCorrectionDialog";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { useMeasureStore } from "@/views/measure/measureStore";
import { MeasureInspector } from "@/views/measure/MeasureInspector";
import { MeasureStage } from "@/views/measure/MeasureStage";
import { MeasureToolbar } from "@/views/measure/MeasureToolbar";
import { choose, clickAsync, enableView, loadI18nAndRo, q, resetMeasure } from "./measureHarness";

const FREQS = [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000];

function result(points: Array<{ id: number; snr_db: number; has_ir?: boolean }>) {
  return {
    type: "measurement_result",
    channel: "left",
    freqs: FREQS,
    measured_dbs: FREQS.map((_, i) => i - 5),
    target_dbs: FREQS.map(() => 0),
    corrected_dbs: FREQS.map(() => 0),
    bands: [{ type: "PK", freq: 100, gain: -4, q: 2 }],
    delay_ms: 0,
    inverted: false,
    point_count: points.length,
    points: points.map((p) => ({ peak_db: -10, has_ir: true, ...p })),
  } as unknown as MeasurementResultMessage;
}

function setRoom(patch: Partial<ReturnType<typeof useToolsStore.getState>["room"]>) {
  useToolsStore.setState((prev) => ({ room: { ...prev.room, ...patch } }));
}

/** `matchMedia` próbapéldány: a megadott lekérdezések igazak, a többi hamis. */
function mockMedia(trueQueries: string[]) {
  vi.stubGlobal("matchMedia", (query: string) => ({
    matches: trueQueries.includes(query),
    media: query,
    addEventListener: () => {},
    removeEventListener: () => {},
  }));
}

beforeAll(() => {
  loadI18nAndRo();
  enableView("csd"); // a vízesés a felületen ki van kapcsolva, a kódja megmaradt
});

let container: HTMLDivElement;
let root: Root;

beforeEach(() => {
  sent.length = 0;
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
  useAppStore.setState({
    lang: "hu",
    connectionPhase: "connected",
    activeView: "tools",
    toolsPage: "measure",
    inspectorOpen: false,
  });
  useDspStore.setState({ caps: ["library", "room_analysis", "room_phase"] });
  useSystemStore.setState({ activeModal: null });
  setRoom({
    step: 3,
    channel: "left",
    result: null,
    resultAt: null,
    measureDone: null,
    pointCount: 0,
    points: [],
    analysis: {},
    measureError: null,
    sweepRunning: false,
    sweepProgress: 0,
    sweepStepId: "",
    appendNextPoint: false,
  });
  resetMeasure("response");
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
  vi.unstubAllGlobals();
  vi.restoreAllMocks();
});

const renderView = () =>
  act(() =>
    root.render(
      <>
        <MeasureToolbar />
        <MeasureStage />
        <MeasureInspector />
        <RoomCorrectionDialog />
      </>
    )
  );
const ingest = (m: unknown) => act(() => useToolsStore.getState().ingestServerMessage(m as never));
const alertDialog = () => document.querySelector('[role="alertdialog"]') as HTMLElement | null;
const button = (root_: ParentNode, text: string) =>
  [...root_.querySelectorAll("button")].find((b) => b.textContent?.trim() === text) as HTMLElement | undefined;

describe("F4: mérés közbeni bezárás", () => {
  it("üresjáratban a bezárás kérdés nélkül zár, és nem küld leállítást", async () => {
    useSystemStore.setState({ activeModal: "roomCorrection" });
    renderView();
    await clickAsync(button(q("dialog-room-correction")!, "Bezárás") ?? null);
    expect(useSystemStore.getState().activeModal).toBeNull();
    expect(sent.some((m) => m.type === "stop_measurement")).toBe(false);
  });

  it("mérés közben megerősítést kér; a Mégse a mérést tovább futtatja, a megerősítés leállítja és bezár", async () => {
    setRoom({ sweepRunning: true, sweepStepId: "sweep_playback", sweepProgress: 0.4 });
    useSystemStore.setState({ activeModal: "roomCorrection" });
    renderView();

    await clickAsync(button(q("dialog-room-correction")!, "Bezárás") ?? null);
    expect(alertDialog()?.textContent).toContain("A mérés leáll. Bezárod?");
    expect(useSystemStore.getState().activeModal).toBe("roomCorrection");
    expect(sent.some((m) => m.type === "stop_measurement")).toBe(false);

    // Mégse: a mérés fut tovább, a dialógus nyitva marad
    await clickAsync(button(alertDialog()!, "Mégse") ?? null);
    expect(alertDialog()).toBeNull();
    expect(useToolsStore.getState().room.sweepRunning).toBe(true);
    expect(useSystemStore.getState().activeModal).toBe("roomCorrection");
    expect(sent.some((m) => m.type === "stop_measurement")).toBe(false);

    // Újra bezárás, most megerősítve
    await clickAsync(button(q("dialog-room-correction")!, "Bezárás") ?? null);
    await clickAsync(button(alertDialog()!, "Leállítás és bezárás") ?? null);
    expect(sent.some((m) => m.type === "stop_measurement")).toBe(true);
    expect(useToolsStore.getState().room.sweepRunning).toBe(false);
    expect(useSystemStore.getState().activeModal).toBeNull();
  });

  it("az X gomb is ugyanígy kérdez", async () => {
    setRoom({ sweepRunning: true, sweepStepId: "sweep_playback" });
    useSystemStore.setState({ activeModal: "roomCorrection" });
    renderView();
    const x = q("dialog-room-correction")!.querySelector<HTMLElement>('button[aria-label="Bezárás"]');
    await clickAsync(x);
    expect(alertDialog()).not.toBeNull();
    expect(sent.some((m) => m.type === "stop_measurement")).toBe(false);
  });
});

describe("F4: az inspektor összegzése", () => {
  it("csak az elemezhető pontok számát írja (nem becsült IR-számot)", () => {
    // vegyes sorozat: két pont, ebből egynek van megtartott impulzusválasza
    ingest(result([{ id: 1, snr_db: 40, has_ir: true }, { id: 2, snr_db: 35, has_ir: false }]));
    renderView();
    const head = q("meas-sec-points")!.querySelector("h2")!.textContent ?? "";
    expect(head).toContain("2 pont · 1 elemezhető");
    expect(head).not.toContain("IR");
  });
});

describe("F4: keskeny és telefonos elrendezés", () => {
  beforeEach(() => ingest(result([{ id: 1, snr_db: 40 }, { id: 2, snr_db: 35 }])));

  it("asztali szélességen kétszintű választó van, lenyíló nincs", () => {
    renderView();
    expect(q("meas-groups")).not.toBeNull();
    expect(q("meas-view-select")).toBeNull();
    expect(q("meas-sheet-open")).toBeNull();
  });

  /** Az eszköztár mért szélességei szintenként (a jsdom nem rendez): `need[szint]` px-et kérne, `avail` px van. */
  function mockToolbarWidths(need: Record<string, number>, avail: number) {
    vi.spyOn(HTMLElement.prototype, "scrollWidth", "get").mockImplementation(function (this: HTMLElement) {
      return this.dataset.testid === "meas-toolbar" ? (need[this.dataset.level ?? "0"] ?? 0) : 0;
    });
    vi.spyOn(HTMLElement.prototype, "clientWidth", "get").mockImplementation(function (this: HTMLElement) {
      return this.dataset.testid === "meas-toolbar" ? avail : 0;
    });
  }

  it("ha a szöveges változat nem fér el, az ikonos vissza gombbal marad a kétszintű választó (egy sor)", () => {
    mockToolbarWidths({ "0": 1100, "1": 780 }, 800);
    renderView();
    expect(q("meas-toolbar")?.dataset.level).toBe("1");
    expect(q("meas-groups")).not.toBeNull();
    expect(q("meas-view-select")).toBeNull();
    expect(q("meas-back")?.getAttribute("aria-label")).toBe("Eszközök");
    expect(q("meas-back")?.textContent?.trim()).toBe("");
  });

  it("ha az ikonos változat sem fér el, a két szint egy csoportosított lenyílóba kerül; a választás a nézetet váltja", () => {
    mockToolbarWidths({ "0": 1300, "1": 1200 }, 800);
    renderView();
    expect(q("meas-toolbar")?.dataset.level).toBe("2");
    expect(q("meas-groups")).toBeNull();
    const sel = q("meas-view-select") as HTMLSelectElement;
    expect(sel).not.toBeNull();
    expect(sel.value).toBe("response");
    const groups = [...sel.querySelectorAll("optgroup")].map((g) => g.label);
    expect(groups).toEqual(["Frekvencia", "Idő", "Lecsengés", "Utózengés"]);
    choose(sel, "phase");
    expect(useMeasureStore.getState().view).toBe("phase");
    expect((q("meas-view-select") as HTMLSelectElement).value).toBe("phase");
    // nem 768 alatt: nincs alsó fiók gomb, az „Új mérés…” felirata látszik
    expect(q("meas-sheet-open")).toBeNull();
    expect(q("btn-meas-new")?.textContent).toContain("Új mérés");
  });

  it("telefonon az „Új mérés…” csak ikon (hozzáférhető névvel), és az alsó fiók nyitógombja kapcsolja az inspektort", async () => {
    mockMedia(["(max-width: 767px)"]);
    renderView();
    const add = q("btn-meas-new")!;
    expect(add.textContent?.trim()).toBe("");
    expect(add.getAttribute("aria-label")).toBe("Új mérés…");
    expect(q("meas-back")?.getAttribute("aria-label")).toBe("Eszközök");

    const open = q("meas-sheet-open")!;
    expect(open.textContent).toContain("Mérések és beállítások");
    expect(open.textContent).toContain("2 pont");
    expect(open.getAttribute("aria-expanded")).toBe("false");
    await clickAsync(open);
    expect(useAppStore.getState().inspectorOpen).toBe(true);
    expect(q("meas-sheet-open")?.getAttribute("aria-expanded")).toBe("true");
  });
});
