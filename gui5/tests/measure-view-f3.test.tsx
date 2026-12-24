/**
 * F3: az Eszközök › Mérés nézet a valódi komponensekkel (eszköztár, színpad, inspektor, mérődialógus).
 * Ellenőrzi: kétszintű választó `aria-pressed`-del és nyílbillentyűvel; pontosan egy kitöltött elsődleges gomb;
 * a 3 lépéses dialógus a „Kész” sorral és az „Eredmény megnézése” navigációval; a motor belső lépésneve nem látszik;
 * a csatlakozáskori pontlista-lekérés (mezők nélküli `measurement_recompute`) és a „nincs pont” válasz elnyelése;
 * az EQ-műveletek ugyanazokat a WS-üzeneteket küldik; a pont törlése megerősítést kér.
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
import { ROOM_VERIFY_CAP, useToolsStore } from "@/store/toolsStore";
import { roomAppliedKey, roomPrimaryAction } from "@/views/measure/roomPrimary";
import { useMeasureStore } from "@/views/measure/measureStore";
import { MeasureStage } from "@/views/measure/MeasureStage";
import { MeasureInspector } from "@/views/measure/MeasureInspector";
import { MeasureToolbar } from "@/views/measure/MeasureToolbar";
import { click, clickAsync, loadI18nAndRo, q, resetMeasure } from "./measureHarness";

const FREQS = [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000];
const BANDS = [{ type: "PK", freq: 100, gain: -4, q: 2 }];

function result(points: Array<{ id: number; snr_db: number }>, extra: Partial<MeasurementResultMessage> = {}) {
  return {
    type: "measurement_result",
    channel: "left",
    freqs: FREQS,
    measured_dbs: FREQS.map((_, i) => i - 5),
    target_dbs: FREQS.map(() => 0),
    corrected_dbs: FREQS.map(() => 0),
    bands: BANDS,
    delay_ms: 0,
    inverted: false,
    point_count: points.length,
    points: points.map((p) => ({ ...p, peak_db: -10, has_ir: true })),
    ...extra,
  } as unknown as MeasurementResultMessage;
}

function setRoom(patch: Partial<ReturnType<typeof useToolsStore.getState>["room"]>) {
  useToolsStore.setState((prev) => ({ room: { ...prev.room, ...patch } }));
}

beforeAll(loadI18nAndRo);

let container: HTMLDivElement;
let root: Root;

beforeEach(() => {
  sent.length = 0;
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "tools", toolsPage: "measure" });
  useDspStore.setState({ caps: ["library", "room_analysis", "room_phase"] });
  useSystemStore.setState({ activeModal: null });
  setRoom({
    step: 1,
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
    applied: false,
    appliedPreampDb: null,
    preApplySnapshot: null,
  });
  resetMeasure("response");
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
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
const primaries = () => [...document.querySelectorAll<HTMLElement>(".aq-btn-primary")];

describe("F3: eszköztár", () => {
  it("üres állapot: egy elsődleges gomb (Új mérés…), az üres színpad másodlagos gombbal; a választó aria-pressed", () => {
    renderView();
    expect(q("meas-empty")).not.toBeNull();
    expect(primaries().map((b) => b.dataset.testid)).toEqual(["btn-meas-new"]);
    expect(q("btn-meas-empty-new")?.classList.contains("aq-btn-primary")).toBe(false);
    expect(q("btn-meas-page-analysis")?.getAttribute("aria-pressed")).toBe("true");
    expect(q("btn-meas-page-decay")?.getAttribute("aria-pressed")).toBe("false");
    expect(q("meas-view-response")?.getAttribute("aria-pressed")).toBe("true");
    expect(q("meas-view-etc")?.getAttribute("aria-pressed")).toBe("false");
  });

  it("nyílbillentyű a nézetek során: a következő nézet választódik és fókuszt kap; End az utolsó", () => {
    ingest(result([{ id: 1, snr_db: 40 }]));
    renderView();
    // A terv négy oldala: a korábbi csoportsor helyén az Elemzés oldal egy sorban adja a frekvencia- és az időnézeteket
    const views = () => q("meas-views")!;
    act(() => {
      q("meas-view-response")!.focus();
      views().dispatchEvent(new KeyboardEvent("keydown", { key: "ArrowRight", bubbles: true }));
    });
    expect(q("meas-view-phase")?.getAttribute("aria-pressed")).toBe("true");
    expect(document.activeElement).toBe(q("meas-view-phase"));
    expect(useMeasureStore.getState().view).toBe("phase");
    act(() => {
      views().dispatchEvent(new KeyboardEvent("keydown", { key: "End", bubbles: true }));
    });
    expect(q("meas-view-step")?.getAttribute("aria-pressed")).toBe("true");
    expect(useMeasureStore.getState().view).toBe("step");
    // a lecsengés nézetei a saját oldalukon vannak
    expect(q("meas-view-csd")).toBeNull();
    click(q("btn-meas-page-decay"));
    expect(q("meas-view-csd")).not.toBeNull();
    expect(q("meas-view-acoustics")).not.toBeNull();
    expect(q("meas-view-step")).toBeNull();
  });

  it("kapcsolat nélkül az „Új mérés…” tiltott, a színpad felirata szól", () => {
    ingest(result([{ id: 1, snr_db: 40 }]));
    useAppStore.setState({ connectionPhase: "disconnected" });
    renderView();
    expect((q("btn-meas-new") as HTMLButtonElement).disabled).toBe(true);
    expect(q("meas-offline")).not.toBeNull();
  });

  it("„Új mérés…” pont nélkül az 1. lépésen, ponttal a 3. lépésen hozzáfűzésre készen nyitja a dialógust", async () => {
    renderView();
    await clickAsync(q("btn-meas-new"));
    expect(useSystemStore.getState().activeModal).toBe("roomCorrection");
    expect(useToolsStore.getState().room.step).toBe(1);
    expect(q("room-step-1")).not.toBeNull();

    act(() => useSystemStore.setState({ activeModal: null }));
    ingest(result([{ id: 1, snr_db: 40 }]));
    await clickAsync(q("btn-meas-new"));
    expect(useToolsStore.getState().room.step).toBe(3);
    expect(useToolsStore.getState().room.appendNextPoint).toBe(true);
    expect((q("room-append-yes") as HTMLInputElement).checked).toBe(true);
  });
});

describe("F3: a 3 lépéses mérődialógus", () => {
  it("3 lépés; a még be nem járt lépés nem választható; EQ és elemzés nincs benne", () => {
    act(() => useSystemStore.setState({ activeModal: "roomCorrection" }));
    renderView();
    expect(q("room-step-pill-1")).not.toBeNull();
    expect(q("room-step-pill-3")).not.toBeNull();
    expect(q("room-step-pill-4")).toBeNull();
    expect((q("room-step-pill-3") as HTMLButtonElement).disabled).toBe(true);
    const dlg = q("dialog-room-correction")!;
    expect(dlg.querySelector('[data-testid="btn-room-apply"]')).toBeNull();
    expect(dlg.querySelector('[data-testid^="room-an-"]')).toBeNull();
  });

  it("mérés közben a motor belső lépésneve nem látszik, hanem a jelentése", () => {
    setRoom({ step: 3 });
    act(() => useSystemStore.setState({ activeModal: "roomCorrection" }));
    renderView();
    ingest({ type: "measurement_started" });
    ingest({ type: "measurement_progress", step_id: "sweep_playback", progress: 0.3 });
    const status = q("room-sweep-status")!.textContent!;
    expect(status).toContain("Mérőjel lejátszása és felvétele…");
    expect(status).toContain("30%");
    ingest({ type: "measurement_progress", step_id: "deconvolution", progress: 0.8 });
    expect(q("room-sweep-status")!.textContent).toContain("Feldolgozás…");
    expect(document.body.textContent).not.toContain("sweep_playback");
    expect(document.body.textContent).not.toContain("deconvolution");
  });

  it("kész: „Kész: N. pont felvéve (SNR)”, „Még egy pont”, és az egyetlen elsődleges „Eredmény megnézése” a nézetre visz", async () => {
    setRoom({ step: 3 });
    act(() => useSystemStore.setState({ activeModal: "roomCorrection" }));
    useAppStore.setState({ toolsPage: "cards", activeView: "sound" });
    useMeasureStore.setState({ view: "phase" });
    renderView();
    ingest({ type: "measurement_started" });
    ingest(result([{ id: 4, snr_db: 38.26 }, { id: 7, snr_db: 41.04 }]));
    expect(useToolsStore.getState().room.step).toBe(3);
    expect(q("room-measure-done")?.textContent).toContain("Kész: 2. pont felvéve (SNR 41.0 dB).");
    const dlg = q("dialog-room-correction")!;
    expect([...dlg.querySelectorAll(".aq-btn-primary")].map((b) => (b as HTMLElement).dataset.testid)).toEqual([
      "btn-room-view-result",
    ]);
    // A lépés-sáv a dialógusban marad; a láblécben 3. lépésnél nincs „Tovább”
    expect(q("btn-room-next")).toBeNull();

    await clickAsync(q("btn-room-view-result"));
    expect(useSystemStore.getState().activeModal).toBeNull();
    expect(useAppStore.getState().activeView).toBe("tools");
    expect(useAppStore.getState().toolsPage).toBe("measure");
    expect(useMeasureStore.getState().view).toBe("response");
    expect(useMeasureStore.getState().selectedPointId).toBe(7);
    // G4-1b: a mérés után az Eredmény oldal nyílik (az Elemzés onnan egy kattintás, a Frekvenciamenet előre kiválasztva)
    expect(useMeasureStore.getState().page).toBe("result");
  });

  it("„Még egy pont”: hozzáfűzés, a Kész sor eltűnik, az indítógomb újra ott van", async () => {
    setRoom({ step: 3 });
    act(() => useSystemStore.setState({ activeModal: "roomCorrection" }));
    renderView();
    ingest(result([{ id: 1, snr_db: 40 }]));
    await clickAsync(q("btn-room-another"));
    expect(q("room-measure-done")).toBeNull();
    expect(useToolsStore.getState().room.appendNextPoint).toBe(true);
    expect(q("btn-room-start-sweep")).not.toBeNull();
    await clickAsync(q("btn-room-start-sweep"));
    expect(sent.at(-1)).toMatchObject({ type: "start_measurement" });
  });
});

describe("F3: a megőrzött pontok csatlakozáskor (mezők nélküli measurement_recompute)", () => {
  it("a kérés csak a típust küldi; a „nincs pont” válasz nem mérési hiba", () => {
    useToolsStore.getState().syncMeasurementPoints();
    expect(sent.at(-1)).toEqual({ type: "measurement_recompute" });
    ingest({ type: "measurement_error", step_id: "analysis", error: "NO_POINTS", message: "" });
    expect(useToolsStore.getState().room.measureError).toBeNull();
    // a lekérés lezárult: egy későbbi, valódi hiba már megjelenik
    ingest({ type: "measurement_error", step_id: "analysis", error: "NO_POINTS", message: "" });
    expect(useToolsStore.getState().room.measureError).toBe("NO_POINTS");
  });

  it("ha van megőrzött pont, a válasz a pontlistát és az eredményt tölti, a „Kész” sor nélkül", () => {
    useToolsStore.getState().syncMeasurementPoints();
    ingest(result([{ id: 3, snr_db: 40 }], { recomputed: true } as never));
    const room = useToolsStore.getState().room;
    expect(room.points.map((p) => p.id)).toEqual([3]);
    expect(room.result).not.toBeNull();
    expect(room.measureDone).toBeNull();
  });

  it("10 s után a lekérés lejár, és a hiba újra hibaként jelenik meg", () => {
    vi.useFakeTimers();
    try {
      useToolsStore.getState().syncMeasurementPoints();
      vi.advanceTimersByTime(10001);
      ingest({ type: "measurement_error", step_id: "analysis", error: "BUSY", message: "" });
      expect(useToolsStore.getState().room.measureError).toBe("BUSY");
    } finally {
      vi.useRealTimers();
    }
  });
});

describe("F3: inspektor", () => {
  it("Frekvenciamenet: a Szobakorrekció magától nyitva; az alkalmazás és a visszavonás a korábbi üzeneteket küldi", () => {
    ingest(result([{ id: 1, snr_db: 40 }]));
    renderView();
    expect(q("meas-sec-eq-toggle")?.getAttribute("aria-expanded")).toBe("true");
    // Van mérés, a korrekció nincs alkalmazva: az egyetlen kiemelt gomb a „Korrekció alkalmazása” (az „Új mérés…” sima)
    expect(primaries().map((b) => b.dataset.testid)).toEqual(["btn-room-apply"]);
    expect(q("btn-meas-new")?.classList.contains("aq-btn-primary")).toBe(false);    click(q("btn-room-apply"));
    const apply = sent.at(-1) as Record<string, unknown>;
    expect(apply).toMatchObject({ type: "apply_measurement", channel: "left", bands: BANDS, delay_ms: 0, invert: false });
    expect(typeof apply.preamp_db).toBe("number");
    expect(useToolsStore.getState().room.applied).toBe(true);
    const n = sent.length;
    click(q("btn-room-undo"));
    // a visszavonás a mentett EQ-t és előerősítést küldi vissza (a modul-kapcsoló a dspStore saját üzenete)
    expect(sent.slice(n, n + 2).map((m) => m.type)).toEqual(["set_eq", "set_preamp"]);
    expect(useToolsStore.getState().room.applied).toBe(false);
  });

  it("mindig pontosan egy kiemelt gomb van, a soron következő teendőé (négy állapot és a telefonos mérés)", async () => {
    // 1. Nincs mérés: „Új mérés…”
    renderView();
    expect(primaries().map((b) => b.dataset.testid)).toEqual(["btn-meas-new"]);
    // 2. Van mérés, nincs alkalmazva: „Korrekció alkalmazása”
    ingest(result([{ id: 1, snr_db: 40 }]));
    expect(primaries().map((b) => b.dataset.testid)).toEqual(["btn-room-apply"]);
    // 3. Alkalmazva, nincs profilba mentve: „Mentés profilként”
    click(q("btn-room-apply"));
    expect(useToolsStore.getState().room.applied).toBe(true);
    expect(primaries().map((b) => b.dataset.testid)).toEqual(["btn-room-save-profile"]);
    // 4. Alkalmazva és mentve: ha a motor tud ellenőrző mérést, az; különben nincs kiemelt gomb
    act(() => useMeasureStore.getState().setProfileSavedKey(roomAppliedKey(useToolsStore.getState().room)));
    act(() => useDspStore.setState({ caps: [] }));
    expect(primaries()).toEqual([]);
    act(() => useDspStore.setState({ caps: [ROOM_VERIFY_CAP] }));
    expect(primaries().map((b) => b.dataset.testid)).toEqual(["btn-room-verify-open"]);
    // A mentés az akkori állapotra szól: visszavonás és újabb alkalmazás után más hangerő-tartalékkal újra a mentés jön
    click(q("btn-room-undo"));
    expect(primaries().map((b) => b.dataset.testid)).toEqual(["btn-room-apply"]);
    act(() => setRoom({ applied: true, appliedPreampDb: -7.5 }));
    expect(primaries().map((b) => b.dataset.testid)).toEqual(["btn-room-save-profile"]);
    // Telefonos mérésnél nincs alkalmazás: „Új mérés…”
    act(() => setRoom({ applied: false }));
    ingest(result([{ id: 1, snr_db: 40 }], { points: [{ id: 1, snr_db: 40, peak_db: -10, has_ir: true, mic_id: "remote:phone:usb-1" }] as never }));
    expect(primaries().map((b) => b.dataset.testid)).toEqual(["btn-meas-new"]);
  });

  it("a kiemelt gomb szabálya táblázatként", () => {
    const base = { hasResult: true, phone: false, applied: true, saved: true, canVerify: true };
    expect(roomPrimaryAction({ ...base, hasResult: false })).toBe("new");
    expect(roomPrimaryAction({ ...base, phone: true })).toBe("new");
    expect(roomPrimaryAction({ ...base, applied: false, saved: false })).toBe("apply");
    expect(roomPrimaryAction({ ...base, saved: false })).toBe("save");
    expect(roomPrimaryAction(base)).toBe("verify");
    expect(roomPrimaryAction({ ...base, canVerify: false })).toBeNull();
  });

  it("más nézetben a Szobakorrekció csukva, a fejléce az állapotot mutatja; a Nézet beállításai csak ahol van mit", () => {    ingest(result([{ id: 1, snr_db: 40 }]));
    useMeasureStore.setState({ view: "etc" });
    renderView();
    expect(q("meas-sec-eq-toggle")?.getAttribute("aria-expanded")).toBe("false");
    expect(q("meas-sec-eq-toggle")?.textContent).toContain("nincs alkalmazva");
    expect(q("meas-sec-settings")).toBeNull();
    click(q("meas-view-step"));
    click(q("meas-view-phase"));
    expect(q("meas-sec-settings")).not.toBeNull();
  });

  it("pont törlése a ⋯ menüből megerősítést kér; csak a megerősítés küldi a törlést", async () => {
    ingest(result([{ id: 1, snr_db: 40 }, { id: 2, snr_db: 35 }]));
    renderView();
    expect(q("meas-point-2")?.textContent).toContain("2. pont");
    await clickAsync(q("meas-point-menu-2"));
    await clickAsync(q("meas-point-delete-2"));
    expect(sent.some((m) => m.type === "measurement_delete_point")).toBe(false);
    const dlg = document.querySelector('[role="alertdialog"]') as HTMLElement;
    expect(dlg?.textContent).toContain("Törlöd: 2. pont?");
    const confirm = [...dlg.querySelectorAll("button")].find((b) => b.textContent === "Pont törlése")!;
    await clickAsync(confirm);
    expect(sent.at(-1)).toMatchObject({ type: "measurement_delete_point", point_id: 2 });
  });

  it("átnevezés: a név a listában és a jelmagyarázatban is megjelenik", async () => {
    ingest(result([{ id: 1, snr_db: 40 }]));
    renderView();
    await clickAsync(q("meas-point-menu-1"));
    await clickAsync(q("meas-point-rename-1"));
    const input = document.querySelector<HTMLInputElement>('[role="dialog"] input.aq-text-input')!;
    expect(input.value).toBe("1. pont");
    await act(async () => {
      const setter = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!;
      setter.call(input, "Hallgatási pont");
      input.dispatchEvent(new Event("input", { bubbles: true }));
    });
    await act(async () => {
      input.form!.requestSubmit();
    });
    expect(q("meas-point-1")?.textContent).toContain("Hallgatási pont");
  });

  it("a felületen nincs belső azonosító (motorképesség, lépés- és fajtanév)", () => {
    ingest(result([{ id: 1, snr_db: 40 }]));
    for (const v of ["response", "phase", "group_delay", "fdw", "etc", "step", "csd", "acoustics"] as const) {
      act(() => useMeasureStore.setState({ view: v }));
      renderView();
      const text = container.textContent ?? "";
      for (const bad of ["room_phase", "room_analysis", "sweep_playback", "analysis_", "min_phase", "group_delay"])
        expect(text, `${v}: ${bad}`).not.toContain(bad);
    }
  });
});
