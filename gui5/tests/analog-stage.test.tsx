import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { STORAGE_ANALOG_MACHINE, STORAGE_ANALOG_STYLES } from "@/analog/analogSettings";
import { mediaChangedForMachines } from "@/analog/useAnalogFeed";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { AnalogStage } from "@/views/sound/AnalogStage";
import { ProfileToolbar } from "@/views/sound/ProfileToolbar";
import type { SpectrumMessage } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

describe("Analóg fül (V1b): nézetváltó, mentett választás, adatfolyam", () => {
  let container: HTMLDivElement;
  let root: Root;
  let spectrumListener: ((m: SpectrumMessage) => void) | null;
  let rafQueue: Array<FrameRequestCallback>;
  let now: number;
  let hidden: boolean;

  beforeAll(() => {
    const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(code, sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  });

  beforeEach(() => {
    localStorage.clear();
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    spectrumListener = null;
    rafQueue = [];
    now = 10_000;
    hidden = false;
    vi.spyOn(wsSession, "subscribeSpectrum").mockImplementation((l) => {
      spectrumListener = l;
      return () => {
        spectrumListener = null;
      };
    });
    vi.spyOn(wsSession, "sendEngineMessage").mockReturnValue(true);
    vi.spyOn(window, "requestAnimationFrame").mockImplementation((cb) => {
      rafQueue.push(cb);
      return rafQueue.length;
    });
    vi.spyOn(window, "cancelAnimationFrame").mockImplementation(() => {});
    vi.spyOn(performance, "now").mockImplementation(() => now);
    // Álfalióra: a pozíció-interpoláció Date.now()-t olvas; valódi órával a gép terhelése elcsúsztatná.
    vi.spyOn(Date, "now").mockImplementation(() => 1_700_000_000_000);
    vi.spyOn(document, "hidden", "get").mockImplementation(() => hidden);
    useAppStore.setState({ lang: "hu", connectionPhase: "connected", occluded: false });
    useDspStore.setState({
      stageMode: "curve",
      analogMachine: "vu",
      analogStyles: { reel: "metal", tt: "metal", vu: "metal", led: "card" },
    });
    usePlayerStore.setState({
      media: {
        ...usePlayerStore.getState().media,
        available: true,
        live: false,
        playing: true,
        position: 0,
        positionAtMs: Date.now(),
        duration: 100,
        fmt: { rate: 48000, bits: 16 },
      },
    });
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    vi.restoreAllMocks();
  });

  /** A sorban álló képkockák lefuttatása 16,7 ms-os lépéssel; visszaadja, hány képkocka futott. */
  function runFrames(maxFrames: number): number {
    let n = 0;
    while (rafQueue.length > 0 && n < maxFrames) {
      const cb = rafQueue.shift()!;
      now += 1000 / 60;
      act(() => cb(now));
      n++;
    }
    return n;
  }

  const sendSpectrum = (m: SpectrumMessage) => act(() => spectrumListener?.(m));
  const needleAngle = (i: number) => {
    const g = container.querySelector(`[data-testid="analog-drawing"] [data-part="needle${i}"]`);
    const tr = g?.getAttribute("transform") ?? "";
    return Number(/rotate\(([-\d.]+)/.exec(tr)?.[1]);
  };

  it("a nézetváltóban ott az Analóg gomb, és a színpadot átváltja", () => {
    act(() => root.render(<ProfileToolbar />));
    const btn = container.querySelector<HTMLButtonElement>('[data-testid="btn-stage-analog"]');
    expect(btn?.textContent).toContain("Analóg");
    expect(btn?.getAttribute("aria-pressed")).toBe("false");
    act(() => btn?.click());
    expect(useDspStore.getState().stageMode).toBe("analog");
    expect(btn?.getAttribute("aria-pressed")).toBe("true");
  });

  it("a gép és a gépenkénti stílus mentett beállítás", () => {
    act(() => root.render(<AnalogStage />));
    const click = (id: string) =>
      act(() => container.querySelector<HTMLButtonElement>(`[data-testid="${id}"]`)?.click());

    click("btn-analog-machine-tt");
    expect(localStorage.getItem(STORAGE_ANALOG_MACHINE)).toBe("tt");
    expect(container.querySelector('[data-testid="analog-drawing"]')?.getAttribute("data-machine")).toBe("tt");

    click("btn-analog-style-wood");
    expect(JSON.parse(localStorage.getItem(STORAGE_ANALOG_STYLES)!)).toEqual({
      reel: "metal",
      tt: "wood",
      vu: "metal",
      led: "card",
    });

    // a másik gépnek megmarad a saját stílusa
    click("btn-analog-machine-reel");
    expect(container.querySelector('[data-testid="btn-analog-style-metal"]')?.getAttribute("aria-pressed")).toBe("true");
    click("btn-analog-machine-tt");
    expect(container.querySelector('[data-testid="btn-analog-style-wood"]')?.getAttribute("aria-pressed")).toBe("true");
  });

  it("a két tű külön mozog, és 300 ms üzenet nélkül visszaesik; utána nincs több képkocka", () => {
    act(() => root.render(<AnalogStage />));
    expect(spectrumListener).not.toBeNull();
    runFrames(5);

    // ~1 s jel: bal −16, jobb −28 dBFS RMS
    for (let i = 0; i < 60; i++) {
      sendSpectrum({ type: "spectrum", peak: -13, peak_l: -13, peak_r: -25, rms_l: -16, rms_r: -28 });
      runFrames(1);
    }
    const left = needleAngle(0);
    const right = needleAngle(1);
    expect(left).toBeGreaterThan(right + 10);
    expect(left).toBeGreaterThan(5); // −16 dBFS = +2 VU, a skála jobb oldalán
    expect(right).toBeLessThan(-15);
    expect(container.querySelector('[data-testid="analog-readout"]')?.textContent).toMatch(/Bal −16,0 dBFS RMS · Jobb −28,0 dBFS RMS/);
    expect(container.querySelector('[data-testid="analog-source-badge"]')?.textContent).toBe("Saját lejátszó");

    // szünet: a motor nem küld több spectrumot
    act(() =>
      usePlayerStore.setState({ media: { ...usePlayerStore.getState().media, playing: false, positionAtMs: Date.now() } })
    );
    runFrames(17); // ~283 ms: még az utolsó szinten
    expect(needleAngle(0)).toBeGreaterThan(5);
    const ran = runFrames(600);
    expect(needleAngle(0)).toBeCloseTo(-42, 0);
    expect(needleAngle(1)).toBeCloseTo(-42, 0);
    expect(ran).toBeLessThan(600); // a hurok magától leállt
    expect(rafQueue.length).toBe(0);
    expect(container.querySelector('[data-testid="analog-drawing"]')?.getAttribute("data-state")).toBe("paused");
  });

  it("rejtett ablakban nem kér képkockát", () => {
    hidden = true;
    act(() => root.render(<AnalogStage />));
    sendSpectrum({ type: "spectrum", peak: -13, peak_l: -13, peak_r: -25, rms_l: -16, rms_r: -28 });
    expect(rafQueue.length).toBe(0);

    // eltakart natív ablaknál sem
    hidden = false;
    act(() => useAppStore.setState({ occluded: true }));
    sendSpectrum({ type: "spectrum", peak: -13, peak_l: -13, peak_r: -25, rms_l: -16, rms_r: -28 });
    expect(rafQueue.length).toBe(0);

    // újra látható: indul
    act(() => useAppStore.setState({ occluded: false }));
    expect(rafQueue.length).toBe(1);
  });

  it("szünetben az ismétlődő status (álló pozíció) nem indít képkockát; pozícióugrás igen", () => {
    act(() =>
      usePlayerStore.setState({ media: { ...usePlayerStore.getState().media, playing: false, position: 30 } })
    );
    act(() => root.render(<AnalogStage />));
    runFrames(400);
    expect(rafQueue.length).toBe(0);
    const base = usePlayerStore.getState().media;
    act(() => usePlayerStore.setState({ media: { ...base, positionAtMs: base.positionAtMs + 500 } }));
    expect(mediaChangedForMachines(usePlayerStore.getState().media, base)).toBe(false);
    expect(rafQueue.length).toBe(0);
    act(() => usePlayerStore.setState({ media: { ...base, position: 60 } }));
    expect(rafQueue.length).toBe(1);
  });

  it("régebbi motor: a rajz helyén kimondja, hogy nincs csatornánkénti szint (R20), a számkijelzés üres", () => {
    act(() => root.render(<AnalogStage />));
    runFrames(3);
    // amíg nem jött spectrum, nem tudjuk, régebbi-e a motor: nem állítjuk
    expect(container.querySelector('[data-testid="analog-panel"]')).toBeNull();
    sendSpectrum({ type: "spectrum", peak: -6 });
    runFrames(3);
    const panel = container.querySelector('[data-testid="analog-panel"]');
    expect(panel?.getAttribute("data-panel")).toBe("nocap");
    expect(panel?.textContent).toContain("nem küld csatornánkénti szintet");
    expect(container.querySelector('[data-testid="analog-caption"]')?.textContent).not.toContain(
      "nem küld csatornánkénti szintet"
    );
    expect(container.querySelector('[data-testid="analog-readout"]')?.textContent).toBe("");
  });
});
