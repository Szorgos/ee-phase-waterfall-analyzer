/**
 * A3: Mélyvágás-kérdés a szobamérés végén (M1–M13 és a 10 pontosítás).
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import {
  applySubsonicToCurve,
  subsonicCardInfo,
  subsonicLossDb,
  subsonicWarnLevel,
} from "@/dsp/subsonic";
import { useAppStore } from "@/store/appStore";
import { useDetailedStore } from "@/store/detailedStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import { CorrectionPanel } from "@/views/measure/CorrectionPanel";
import { useMeasureStore } from "@/views/measure/measureStore";
import { commonRange, ResultPage } from "@/views/measure/ResultPage";
import { useT } from "@/views/measure/useMeasureModel";
import type { MeasurementResultMessage } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

beforeAll(() => {
  if (typeof globalThis.ResizeObserver === "undefined") {
    globalThis.ResizeObserver = class {
      observe() {}
      unobserve() {}
      disconnect() {}
    } as unknown as typeof ResizeObserver;
  }
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
});

const FREQS = [20, 25, 30, 36, 42, 50, 63, 100, 200, 500, 1000, 4000, 16000];
const FLAT_DB = FREQS.map(() => 0);

function makeResult(over: Partial<MeasurementResultMessage> = {}): MeasurementResultMessage {
  return {
    type: "measurement_result",
    channel: "both",
    snr_db: 40,
    speaker_low_cutoff_hz: 42,
    recommended_subsonic_hz: 30,
    freqs: FREQS,
    target_dbs: FLAT_DB,
    measured_dbs: FLAT_DB,
    measured_left_dbs: FREQS.map((f) => (f === 50 ? 6 : 0)),
    measured_right_dbs: FREQS.map((f) => (f === 63 ? 5 : 0)),
    bands: [{ type: 1, freq: 50, gainDb: -4, q: 2, mode: 0, slope: 0, width: 4 }],
    bands_left: [{ type: 1, freq: 50, gainDb: -4, q: 2, mode: 0, slope: 0, width: 4 }],
    bands_right: [{ type: 1, freq: 63, gainDb: -3, q: 2, mode: 0, slope: 0, width: 4 }],
    points: [{ id: 1, snr_db: 40, peak_db: -10, measured_at: 1700000001, mic_id: "usb:umik" }],
    ...over,
  } as unknown as MeasurementResultMessage;
}

let host: HTMLDivElement;
let root: Root;
let send: ReturnType<typeof vi.spyOn>;

beforeEach(() => {
  localStorage.clear();
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  useDspStore.setState({
    caps: ["subsonic_1hz", "profile_chain", "room_detailed"],
    modules: { ...useDspStore.getState().modules, eq: false, convolver: false, limiter: false },
    monoBass: { subsonicHz: 0, amount: 0, freqHz: 100, mode: 0, subMode: 1 },
    monoRuntime: null,
    subsonicUndo: null,
    subsonicEngineHz: 0,
    bands: [],
    bandsR: [],
    eqSplit: false,
    ir: null,
  });
  useMeasureStore.setState({
    subsonicSeriesKey: null,
    subsonicChoice: "none",
    subsonicCustomHz: 20,
    subsonicCustomOpen: false,
  });
  useDetailedStore.setState({
    status: "idle",
    error: null,
    result: null,
    outdated: false,
    choice: "simple",
    busy: false,
    actionError: null,
    listening: null,
  });
  useToolsStore.setState((s) => ({
    room: {
      ...s.room,
      result: makeResult(),
      applied: false,
      appliedDetailed: null,
      appliedPreampDb: null,
      appliedBands: null,
      preApplySnapshot: null,
      refineUndo: [],
      refineAppliedRound: null,
      eqMode: "split",
      bandOff: { common: [], left: [], right: [] },
      abOriginal: false,
    },
  }));
  send = vi.spyOn(wsSession, "sendEngineMessage").mockReturnValue(true);
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
});

afterEach(() => {
  act(() => root.unmount());
  host.remove();
  vi.restoreAllMocks();
});

const q = (id: string) => host.querySelector<HTMLElement>(`[data-testid="${id}"]`);
const click = (el: HTMLElement | null) => act(() => el?.click());
const drag = (el: HTMLInputElement, v: number) =>
  act(() => {
    Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, String(v));
    el.dispatchEvent(new Event("input", { bubbles: true }));
  });
const setMonoCalls = () =>
  send.mock.calls.map((c) => c[0] as { type: string; subsonic?: number; subMode?: number }).filter((m) => m.type === "set_mono");
const applyMeasCalls = () =>
  send.mock.calls.map((c) => c[0] as { type: string; preamp_db?: number }).filter((m) => m.type === "apply_measurement");
const engineSubsonic = (hz: number) =>
  act(() => useDspStore.getState().ingestServerMessage({ type: "state", monoBass: { subsonicHz: hz, amount: 0, freqHz: 100, mode: 0, subMode: 1 } } as never));

function BothViews() {
  const t = useT();
  return (
    <>
      <ResultPage t={t} wheelZoom="ctrl" />
      <CorrectionPanel t={t} />
    </>
  );
}

describe("A3: veszteségképlet és besorolás", () => {
  it("a képlet három ellenőrző száma 42 Hz alsó határnál: 30 → 0,3 dB, 36 → 1,1 dB, 45 → 4,4 dB", () => {
    expect(subsonicLossDb(30, 42).toFixed(1)).toBe("0.3");
    expect(subsonicLossDb(36, 42).toFixed(1)).toBe("1.1");
    expect(subsonicLossDb(45, 42).toFixed(1)).toBe("4.4");
    expect(subsonicLossDb(0, 42)).toBe(0);
    expect(subsonicWarnLevel(30, 42)).toBe("none");
    expect(subsonicWarnLevel(36, 42)).toBe("soft");
    expect(subsonicWarnLevel(45, 42)).toBe("strong");
    const curved = applySubsonicToCurve([20, 42, 1000], [0, 0, 0], 30);
    expect(curved[1]!).toBeCloseTo(-subsonicLossDb(30, 42), 5);
    expect(curved[2]!).toBeCloseTo(0, 4);
  });

  it("M2 / M3 / M4 / M5 kártyamódok", () => {
    expect(subsonicCardInfo(makeResult({ recommended_subsonic_hz: 30, speaker_low_cutoff_hz: 42 }))?.mode).toBe("rec");
    expect(subsonicCardInfo(makeResult({ recommended_subsonic_hz: 0, speaker_low_cutoff_hz: 22, snr_db: 30 }))?.mode).toBe("deep");
    expect(subsonicCardInfo(makeResult({ recommended_subsonic_hz: 0, speaker_low_cutoff_hz: 0, snr_db: 30 }))?.mode).toBe("unknown");
    expect(subsonicCardInfo(makeResult({ recommended_subsonic_hz: 0, speaker_low_cutoff_hz: 22, snr_db: 8 }))?.mode).toBe("unknown");
    expect(subsonicCardInfo(makeResult({ recommended_subsonic_hz: undefined }))).toBeNull();
  });
});

describe("A3: M1–M13 és a 10 pontosítás", () => {
  it("M1/M2: alaphelyzet „Nem”, kártya a btn-room-apply fölött, csak alkalmazáskor megy ki egyetlen set_mono", () => {
    act(() => root.render(<BothViews />));
    const card = q("subsonic-rec")!;
    const applyBtn = q("btn-room-apply")!;
    expect(card).not.toBeNull();
    // A kártya a btn-room-apply fölött van a DOM-ban
    expect(card.compareDocumentPosition(applyBtn) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
    expect(q("subsonic-opt-none")?.getAttribute("aria-checked")).toBe("true");
    expect(setMonoCalls()).toHaveLength(0);

    // „Javasolt: 30 Hz” kiválasztása: még nem küld semmit, élő előnézet + gomb neve
    click(q("subsonic-opt-rec"));
    expect(setMonoCalls()).toHaveLength(0);
    expect(q("subsonic-impact")?.textContent).toContain("0,3 dB");
    expect(q("subsonic-impact")?.textContent).toContain("Korrekció alkalmazása");
    expect(q("subsonic-profile-note")).not.toBeNull();

    // Alkalmazás: előbb apply_measurement, utána egyetlen set_mono (subMode megmarad, M10)
    click(applyBtn);
    expect(applyMeasCalls()).toHaveLength(1);
    expect(setMonoCalls()).toHaveLength(1);
    expect(setMonoCalls()[0]).toMatchObject({ type: "set_mono", subsonic: 30, subMode: 1 });
    const types = send.mock.calls.map((c) => (c[0] as { type: string }).type);
    expect(types.indexOf("apply_measurement")).toBeLessThan(types.indexOf("set_mono"));

    // Pontosítás #4: motor megerősítése előtt nincs „szól”
    expect(q("subsonic-rec")?.getAttribute("data-state")).not.toBe("active");
    engineSubsonic(30);
    expect(q("subsonic-rec")?.getAttribute("data-state")).toBe("active");
    expect(q("subsonic-rec-state")?.textContent).toContain("30 Hz");
    expect(q("subsonic-rec-state")?.textContent).toContain("szól");
  });

  it("M3 és M4: nincs kérdés, csak tájékoztató sor és kézi beállítás (M4-nél nincs kitalált szám)", () => {
    useToolsStore.setState((s) => ({
      room: { ...s.room, result: makeResult({ recommended_subsonic_hz: 0, speaker_low_cutoff_hz: 22, snr_db: 35 }) },
    }));
    act(() => root.render(<BothViews />));
    expect(q("subsonic-rec")?.getAttribute("data-state")).toBe("m3");
    expect(q("subsonic-radios")).toBeNull();
    expect(q("subsonic-rec-text")?.textContent).toContain("mélyre szól");

    act(() =>
      useToolsStore.setState((s) => ({
        room: { ...s.room, result: makeResult({ recommended_subsonic_hz: 0, speaker_low_cutoff_hz: 0 }) },
      }))
    );
    expect(q("subsonic-rec")?.getAttribute("data-state")).toBe("m4");
    expect(q("subsonic-rec-text")?.textContent).toContain("nem derült ki");
    click(q("btn-subsonic-custom-toggle"));
    expect(q("subsonic-impact")?.textContent).toContain("nem ismert");
    expect(setMonoCalls()).toHaveLength(0);
  });

  it("M5: telefonos mérésnél és régi motornál a kártya nem látszik", () => {
    useDspStore.setState({ caps: [] });
    act(() => root.render(<BothViews />));
    expect(q("subsonic-rec")).toBeNull();

    act(() => useDspStore.setState({ caps: ["subsonic_1hz"] }));
    act(() =>
      useToolsStore.setState((s) => ({
        room: {
          ...s.room,
          result: makeResult({ points: [{ id: 1, snr_db: 35, peak_db: -12, mic_id: "remote:phone" }] }),
        },
      }))
    );
    expect(q("subsonic-rec")).toBeNull();
  });

  it("M6 és Pontosítás #2: már bekapcsolt 25 Hz-et a „Nem” nem kapcsol ki; Kikapcsolás és Más érték… működik", () => {
    useDspStore.setState({
      monoBass: { subsonicHz: 25, amount: 0, freqHz: 100, mode: 0, subMode: 1 },
      subsonicEngineHz: 25,
    });
    act(() => root.render(<BothViews />));
    expect(q("subsonic-rec")?.getAttribute("data-state")).toBe("m6");
    expect(q("subsonic-rec-state")?.textContent).toContain("25 Hz");
    expect(q("subsonic-rec-state")?.textContent).toContain("kevesebbet");
    expect(q("btn-subsonic-m6-other")).not.toBeNull();

    // Korrekció alkalmazása M6-nál nem kapcsolja ki a 25 Hz-et
    click(q("btn-room-apply"));
    expect(setMonoCalls()).toHaveLength(0);

    // Más érték… megnyitása: húzás közben nem küld
    act(() => useToolsStore.setState((s) => ({ room: { ...s.room, applied: false } })));
    click(q("btn-subsonic-m6-other"));
    const slider = q("subsonic-custom-range") as HTMLInputElement;
    drag(slider, 28);
    expect(setMonoCalls()).toHaveLength(0);

    // Kikapcsolás gomb küldi a 0-t
    click(q("btn-subsonic-m6-off"));
    expect(setMonoCalls()).toHaveLength(1);
    expect(setMonoCalls()[0]).toMatchObject({ subsonic: 0 });
  });

  it("M7, M8 és M9: 10–60 Hz csúszka húzáskor nem küld, >1 dB és >3 dB figyelmeztet tiltás nélkül, preamp változatlan", () => {
    act(() => root.render(<BothViews />));
    click(q("subsonic-opt-custom"));
    const slider = q("subsonic-custom-range") as HTMLInputElement;
    drag(slider, 36);
    expect(setMonoCalls()).toHaveLength(0);
    expect(q("subsonic-impact")?.textContent).toContain("1,1 dB");
    expect(q("subsonic-warn")?.getAttribute("data-level")).toBe("soft");
    expect((q("btn-room-apply") as HTMLButtonElement).disabled).toBe(false);

    drag(slider, 45);
    expect(setMonoCalls()).toHaveLength(0);
    expect(q("subsonic-impact")?.textContent).toContain("4,4 dB");
    expect(q("subsonic-warn")?.getAttribute("data-level")).toBe("strong");
    expect((q("btn-room-apply") as HTMLButtonElement).disabled).toBe(false);

    click(q("btn-room-apply"));
    expect(applyMeasCalls()[0]!.preamp_db).toBe(0);
    expect(setMonoCalls()).toHaveLength(1);
    expect(setMonoCalls()[0]).toMatchObject({ subsonic: 45 });
  });

  it("Pontosítás #1: sikertelen Részletes alkalmazásnál a mélyvágás sem megy ki, sikeresnél egyszer", async () => {
    const failApply = vi.fn().mockResolvedValue(false);
    const looRow = (id: number) => ({
      pointId: id,
      none: [4, 3, 3, 2] as const,
      simple: [2, 3, 2, 1.5] as const,
      detailed: [1, 2.8, 1.2, 1] as const,
    });
    const detResult = {
      gainCostDb: 1.2,
      advice: "detailed" as const,
      skippedDips: [],
      guardZones: [],
      own: null,
      freqs: FREQS,
      filterLeft: FLAT_DB,
      filterRight: FLAT_DB,
      loo: [looRow(1), looRow(2), looRow(3)],
      reasons: [],
    };
    useDetailedStore.setState({
      status: "ok",
      choice: "detailed",
      result: detResult,
      apply: failApply,
    });
    act(() => root.render(<BothViews />));
    click(q("subsonic-opt-rec"));
    expect(q("subsonic-impact")?.textContent).toContain("Részletes alkalmazása");
    await act(async () => {
      q("btn-room-apply")?.click();
      await Promise.resolve();
    });
    expect(failApply).toHaveBeenCalledTimes(1);
    expect(setMonoCalls()).toHaveLength(0);

    // Sikeres Részletes alkalmazásnál pontosan egyszer megy ki a set_mono
    const okApply = vi.fn().mockResolvedValue(true);
    act(() => useDetailedStore.setState({ apply: okApply }));
    await act(async () => {
      q("btn-room-apply")?.click();
      await Promise.resolve();
    });
    expect(okApply).toHaveBeenCalledTimes(1);
    expect(setMonoCalls()).toHaveLength(1);
    expect(setMonoCalls()[0]).toMatchObject({ type: "set_mono", subsonic: 30 });
  });

  it("Pontosítás #3: visszavonás visszaállítja a pontos korábbi értéket; kézi átállításnál és kör-visszalépésnél nem nyúl hozzá", () => {
    useDspStore.setState({
      monoBass: { subsonicHz: 15, amount: 0, freqHz: 100, mode: 0, subMode: 1 },
      subsonicEngineHz: 0,
    });
    act(() => root.render(<BothViews />));
    click(q("subsonic-opt-rec"));
    click(q("btn-room-apply"));
    expect(setMonoCalls()).toHaveLength(1);
    expect(setMonoCalls()[0]).toMatchObject({ subsonic: 30, subMode: 1 });

    // Együtt ment be: a fő Visszavonás gomb visszaállítja 15 Hz, subMode 1-re
    click(q("btn-room-undo"));
    expect(setMonoCalls()).toHaveLength(2);
    expect(setMonoCalls()[1]).toMatchObject({ subsonic: 15, subMode: 1 });

    // Újra alkalmazás, majd kézi átállítás a Mono modulban (40 Hz) -> Visszavonás nem nyúl hozzá!
    click(q("subsonic-opt-rec"));
    click(q("btn-room-apply"));
    expect(setMonoCalls()).toHaveLength(3);
    act(() => useDspStore.getState().setMono({ subsonicHz: 40 }));
    expect(setMonoCalls()).toHaveLength(4);
    click(q("btn-room-undo"));
    // Nem ment ki újabb set_mono a visszavonástól
    expect(setMonoCalls()).toHaveLength(4);
    expect(useDspStore.getState().monoBass.subsonicHz).toBe(40);

    // Körönkénti visszalépésnél (undoTarget.kind === "round") a mélyvágás marad
    act(() => {
      useDspStore.setState({
        monoBass: { subsonicHz: 30, amount: 0, freqHz: 100, mode: 0, subMode: 1 },
        subsonicUndo: { subsonicHz: 0, subMode: 1, withRoom: true, appliedHz: 30 },
      });
      useToolsStore.setState((s) => ({
        room: {
          ...s.room,
          applied: true,
          refineUndo: [
            {
              round: 1,
              snapshot: { eqOn: true, preamp: 0, eqSplit: false, bands: [], bandsR: [], limiterAutoOn: false, outstage: useDspStore.getState().outstage },
              appliedBands: [],
            } as never,
          ],
        },
      }));
    });
    const beforeRoundUndo = setMonoCalls().length;
    click(q("btn-room-undo"));
    expect(setMonoCalls()).toHaveLength(beforeRoundUndo);
  });

  it("Pontosítás #5, #6, #7: Utána grafikon előnézet, változatlan skála és eltérés + „mélyvágás nélkül”, Hallgasd meg sor", () => {
    act(() => root.render(<BothViews />));
    const devBefore = q("res-deviation")?.textContent;
    expect(q("res-dev-no-sub")).toBeNull();
    expect(q("res-legend-after-nosub-l")).toBeNull();

    click(q("subsonic-opt-rec"));
    // Jelmagyarázat: Utána görbék mélyvágással + nélküle; Előtte változatlan
    expect(q("res-legend-after-l")).not.toBeNull();
    expect(q("res-legend-after-nosub-l")).not.toBeNull();
    expect(q("res-legend-before-nosub-l")).toBeNull();
    // Átlagos eltérés számai változatlanok, alatta a kis sor megjelenik
    expect(q("res-dev-no-sub")?.textContent).toContain("mélyvágás nélkül számolva");
    expect(q("res-deviation")?.textContent?.replace("mélyvágás nélkül számolva", "")).toBe(devBefore);

    // commonRange nem függ a mélyvágástól
    const r = commonRange({
      freqs: FREQS,
      target: FLAT_DB,
      left: { before: FLAT_DB, after: FLAT_DB },
      right: null,
      single: null,
      bandLo: 42,
      bandHi: 16000,
    });
    expect(r).toEqual([-5, 15]);

    // Hallgasd meg: szóló mélyvágásnál jelzi, hogy minden állásban szól
    expect(q("res-listen-subsonic")).toBeNull();
    engineSubsonic(30);
    expect(q("res-listen-subsonic")?.textContent).toContain("minden állásban szól");
  });

  it("Pontosítás #9 és M13: Mentés profilként megjegyzés (profile_chain-nel), és új sorozatnál alaphelyzet", () => {
    useToolsStore.setState((s) => ({ room: { ...s.room, applied: true } }));
    engineSubsonic(30);
    act(() => root.render(<BothViews />));
    click(q("btn-room-save-profile"));
    expect(document.body.textContent).toContain("Teljes lánccal mentett profillal vált");

    // M13: új sorozat megnyitásakor a választás alaphelyzetbe („Nem”) áll
    engineSubsonic(0);
    act(() => useToolsStore.setState((s) => ({ room: { ...s.room, applied: false } })));
    click(q("subsonic-opt-rec"));
    expect(q("subsonic-opt-rec")?.getAttribute("aria-checked")).toBe("true");
    // Másik méréssorozat (más pont-id)
    act(() =>
      useToolsStore.setState((s) => ({
        room: {
          ...s.room,
          result: makeResult({ points: [{ id: 99, snr_db: 40, peak_db: -10, measured_at: 1700009999, mic_id: "usb:umik" }] }),
        },
      }))
    );
    expect(q("subsonic-opt-none")?.getAttribute("aria-checked")).toBe("true");
  });
});
