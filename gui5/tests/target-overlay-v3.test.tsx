/**
 * V3 3b-1 – Célsáv az EQ-vásznon (J4, J4b) felületi és store-integrációs tesztek.
 * A valódi komponenseket (`EqHeaderControls`, `EqSpectrumCanvas`) és store-okat hívja;
 * a WebSocket-küldést (`sendEngineMessage`) megfigyeli.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act, type ReactNode } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { makeLogGrid } from "@/dsp/headphoneTarget";
import { measurementCacheKey, writeCachedCurve } from "@/dsp/hpCurveCache";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useTargetLibrary } from "@/store/targetLibraryStore";
import {
  OWN_HEADPHONE_STORAGE_KEY,
  useTargetOverlayStore,
} from "@/store/targetOverlayStore";
import { useToolsStore } from "@/store/toolsStore";
import { EqHeaderControls } from "@/views/sound/EqHeaderControls";
import { EqSpectrumCanvas } from "@/views/sound/EqSpectrumCanvas";
import type { MeasurementResultMessage } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const INITIAL_DSP = useDspStore.getState();
const INITIAL_TOOLS = useToolsStore.getState();

let container: HTMLDivElement | null = null;
let root: Root | null = null;

function renderNode(node: ReactNode): void {
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
  act(() => {
    root!.render(node);
  });
}

function unmountNode(): void {
  if (root) {
    act(() => {
      root!.unmount();
    });
  }
  container?.remove();
  container = null;
  root = null;
  document.body.innerHTML = "";
}

function byTestId<T extends HTMLElement = HTMLElement>(id: string): T {
  const el = document.querySelector<T>(`[data-testid="${id}"]`);
  if (!el) throw new Error(`Hiányzó elem: data-testid="${id}"`);
  return el;
}

function queryTestId<T extends HTMLElement = HTMLElement>(id: string): T | null {
  return document.querySelector<T>(`[data-testid="${id}"]`);
}

function clickEl(el: HTMLElement): void {
  act(() => {
    el.click();
  });
}

function setControlValue(el: HTMLSelectElement | HTMLInputElement, value: string): void {
  const proto = el instanceof HTMLSelectElement ? HTMLSelectElement.prototype : HTMLInputElement.prototype;
  const setter = Object.getOwnPropertyDescriptor(proto, "value")!.set!;
  act(() => {
    setter.call(el, value);
    el.dispatchEvent(new Event(el instanceof HTMLSelectElement ? "change" : "input", { bubbles: true }));
    el.dispatchEvent(new Event("change", { bubbles: true }));
  });
}

function sampleRoomResult(): MeasurementResultMessage {
  const freqs = makeLogGrid(20, 20000, 12);
  return {
    type: "measurement_result",
    channel: "both",
    snr_db: 42,
    peak_db: -8,
    recommended_preamp_db: -3,
    speaker_low_cutoff_hz: 38,
    point_count: 1,
    points: [],
    freqs,
    measured_dbs: freqs.map((f) => 75 + (f < 100 ? 4 : 0)),
    target_dbs: freqs.map((f) => (f <= 20 ? 4 : f < 160 ? 2 : f <= 1000 ? 0 : -1.5)),
    bands: [],
  };
}

let sendSpy: ReturnType<typeof vi.spyOn>;

beforeAll(() => {
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  (window as unknown as { AQ_I18N: unknown }).AQ_I18N = sandbox.window.AQ_I18N;
});

beforeEach(() => {
  localStorage.clear();
  useDspStore.setState(
    {
      ...INITIAL_DSP,
      hasEngineState: true,
      modules: { ...INITIAL_DSP.modules, eq: true },
      bands: [{ type: 1, mode: 0, slope: 0, freq: 1000, gain: 0, q: 1, width: 4 }],
      preamp: 0,
      eqAutoFit: true,
      eqDbRange: 12,
      eqDbCenter: 0,
    },
    true
  );
  useToolsStore.setState(INITIAL_TOOLS, true);
  useTargetLibrary.setState({ loaded: true, items: [], unreadable: [], readOnly: false, problem: null, chars: 0 });
  useTargetOverlayStore.getState().resetForTests();
  useAppStore.setState({ connectionPhase: "connected", lang: "hu", sampleRate: 48000 });
  sendSpy = vi.spyOn(wsSession, "sendEngineMessage").mockImplementation(() => true);
});

afterEach(() => {
  unmountNode();
  sendSpy.mockRestore();
});

describe("3b-1: Célsáv-popover és WS-szabályok", () => {
  it("a nézetvezérlők nem küldenek WS-üzenetet, max. 3 cél választható, és a btn-eq-open-compare megnyitja az Összevetést", () => {
    renderNode(
      <>
        <EqHeaderControls />
        <EqSpectrumCanvas />
      </>
    );

    clickEl(byTestId("btn-eq-target"));
    expect(byTestId("eq-target-popover")).toBeTruthy();

    // A 3b-2-ben az Összevetés megnyitása gomb jelen van
    expect(byTestId("btn-eq-open-compare")).toBeTruthy();
    // Mérés nélkül a szobakorrekció-gomb nem jelenik meg
    expect(queryTestId("btn-eq-target-use-room")).toBeNull();

    // 3 cél kiválasztása
    setControlValue(byTestId<HTMLSelectElement>("select-eq-target-0"), "builtin:hp_neutral");
    setControlValue(byTestId<HTMLSelectElement>("select-eq-target-1"), "builtin:hp_neutral_bass");
    setControlValue(byTestId<HTMLSelectElement>("select-eq-target-2"), "builtin:hp_neutral_warm");

    // 4. cél nem adható hozzá
    expect(useTargetOverlayStore.getState().addTarget("builtin:iem_neutral")).toBe(false);
    expect(useTargetOverlayStore.getState().slots.filter(Boolean)).toHaveLength(3);

    // Tűrés, normalizálás, dőlés, Minden cél, aktív sáv kapcsolása
    setControlValue(byTestId<HTMLSelectElement>("select-eq-target-tol"), "tight");
    setControlValue(byTestId<HTMLSelectElement>("select-eq-target-norm"), "500");
    setControlValue(byTestId<HTMLInputElement>("input-eq-target-tilt"), "-0.8");
    clickEl(byTestId("chk-eq-target-all"));
    clickEl(byTestId("radio-eq-target-active-1"));

    // Egyetlen WS-üzenet sem ment ki
    expect(sendSpy).not.toHaveBeenCalled();

    // Mérés nélkül a tájékoztató felirat látszik, a tengelyfelirat „dB” marad
    expect(byTestId("eq-target-no-meas-banner").textContent).toContain("Nincs mérés");
    expect(queryTestId("eq-target-expected-badge")).toBeNull();
    expect(byTestId("eq-yaxis-label").textContent?.trim()).toBe("dB");
  });

  it("a „Használat a szobakorrekció céljaként” csak beépített szobacélnál és mérésnél látszik, és pontosan 1 measurement_recompute-ot küld", () => {
    renderNode(
      <>
        <EqHeaderControls />
        <EqSpectrumCanvas />
      </>
    );

    clickEl(byTestId("btn-eq-target"));
    clickEl(byTestId("chk-eq-target-all"));
    setControlValue(byTestId<HTMLSelectElement>("select-eq-target-0"), "builtin:room_warm");

    // Mérés nélkül még beépített szobacélnál sem jelenik meg a gomb
    expect(queryTestId("btn-eq-target-use-room")).toBeNull();

    // Meglévő szobamérés betöltése
    act(() => {
      useToolsStore.getState().loadSavedMeasurement(sampleRoomResult());
    });
    expect(byTestId("btn-eq-target-use-room")).toBeTruthy();

    // Nem beépített (fejhallgató) célra váltva eltűnik
    setControlValue(byTestId<HTMLSelectElement>("select-eq-target-0"), "builtin:hp_neutral");
    expect(queryTestId("btn-eq-target-use-room")).toBeNull();

    // Vissza a „Lejtő” beépített szobacélra (room_balanced, B=3, H=-4.5, K=250) és kattintás
    setControlValue(byTestId<HTMLSelectElement>("select-eq-target-0"), "builtin:room_slope");
    sendSpy.mockClear();
    clickEl(byTestId("btn-eq-target-use-room"));

    expect(sendSpy).toHaveBeenCalledTimes(1);
    const msg = sendSpy.mock.calls[0]![0] as Record<string, unknown>;
    expect(msg).toEqual({
      type: "measurement_recompute",
      target: "room_balanced",
      target_bass_db: 3,
      target_treble_db: -4.5,
      target_knee_hz: 250,
      smoothing: useToolsStore.getState().room.smoothing,
    });
    // Csak a ws_bridge.hpp:4470-4493 által olvasott mezők mennek ki
    expect(Object.keys(msg).sort()).toEqual([
      "smoothing",
      "target",
      "target_bass_db",
      "target_knee_hz",
      "target_treble_db",
      "type",
    ]);
  });

  it("mérés mellett várható nézetbe vált, és a függőleges tengely felirata minden normalizálásnál a tényleges beállítást mondja", () => {
    act(() => {
      useToolsStore.getState().loadSavedMeasurement(sampleRoomResult());
      useTargetOverlayStore.getState().setSlotTarget(0, "builtin:room_balanced");
    });

    renderNode(
      <>
        <EqHeaderControls />
        <EqSpectrumCanvas />
      </>
    );

    expect(byTestId("eq-target-expected-badge").textContent).toContain("Várható: mért + EQ");
    expect(queryTestId("eq-target-no-meas-banner")).toBeNull();

    // Szobamérés + alap sávátlag -> 300–3000 Hz
    expect(byTestId("eq-yaxis-label").textContent).toBe("dB (300–3000 Hz átlaga = 0)");

    // 1 kHz normalizálás
    act(() => useTargetOverlayStore.getState().setNorm("1k"));
    expect(byTestId("eq-yaxis-label").textContent).toBe("dB (1 kHz = 0)");

    // 500 Hz normalizálás
    act(() => useTargetOverlayStore.getState().setNorm("500"));
    expect(byTestId("eq-yaxis-label").textContent).toBe("dB (500 Hz = 0)");

    // Angol nyelven is a tényleges beállítást mondja
    act(() => useAppStore.setState({ lang: "en" }));
    expect(byTestId("eq-yaxis-label").textContent).toBe("dB (500 Hz = 0)");
    act(() => useTargetOverlayStore.getState().setNorm("band"));
    expect(byTestId("eq-yaxis-label").textContent).toBe("dB (300–3000 Hz avg = 0)");

    // Fejhallgató mérés gyorsítótárból + sávátlag -> 200–4000 Hz
    act(() => {
      useAppStore.setState({ lang: "hu" });
      useToolsStore.setState(INITIAL_TOOLS, true);
      const hpItem = { name: "Teszt HP", path: "oratory1990/over-ear/Teszt HP", source: "oratory1990" };
      const hpGrid = makeLogGrid(20, 20000, 12);
      writeCachedCurve(measurementCacheKey(hpItem), { freq: hpGrid, db: hpGrid.map(() => 90) });
      useTargetOverlayStore.getState().setOwnHeadphone(hpItem);
      useTargetOverlayStore.getState().setSlotTarget(0, "builtin:hp_neutral");
      useTargetOverlayStore.getState().setNorm("band");
    });

    expect(byTestId("eq-target-expected-badge").textContent).toContain("Teszt HP");
    expect(byTestId("eq-yaxis-label").textContent).toBe("dB (200–4000 Hz átlaga = 0)");
  });

  it("saját fejhallgató gyorsítótár nélkül nem tölt le magától, hanem „Mérés betöltése” gombot kínál", () => {
    const fetchSpy = vi.spyOn(globalThis, "fetch");
    const hpItem = { name: "Nincs Cache HP", path: "oratory1990/over-ear/Nincs Cache HP", source: "oratory1990" };
    localStorage.setItem(OWN_HEADPHONE_STORAGE_KEY, JSON.stringify(hpItem));
    act(() => {
      useTargetOverlayStore.getState().hydrateFromStorage();
      useTargetOverlayStore.getState().setSlotTarget(0, "builtin:hp_neutral");
    });

    renderNode(
      <>
        <EqHeaderControls />
        <EqSpectrumCanvas />
      </>
    );

    expect(fetchSpy).not.toHaveBeenCalled();
    expect(byTestId("eq-target-no-meas-banner")).toBeTruthy();
    expect(byTestId("btn-eq-target-load-hp-banner")).toBeTruthy();
    expect(byTestId("eq-yaxis-label").textContent?.trim()).toBe("dB");

    fetchSpy.mockRestore();
  });

  it("J1: bekapcsolt célrétegnél a fitEqView a célsáv terjedelmét (lo/hi) is magában foglalja", () => {
    // Lapos EQ (0 dB mindenhol) -> célréteg nélkül minimális tartomány (±1 dB)
    useDspStore.getState().fitEqView();
    const plainRange = useDspStore.getState().eqDbRange;
    expect(plainRange).toBeLessThanOrEqual(2);

    // Nagy eltérésű beépített fejhallgató-cél (+11 dB fül-erősítés + ±3 dB tűrés) -> kiterjed a skála
    useTargetOverlayStore.getState().setSlotTarget(0, "builtin:hp_neutral_bass");
    useDspStore.getState().fitEqView();
    const withTarget = useDspStore.getState();
    expect(withTarget.eqDbRange).toBeGreaterThan(plainRange + 5);
  });
});
