// @vitest-environment jsdom
import fs from "node:fs";
import path from "node:path";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { MeasureStage } from "@/views/measure/MeasureStage";
import { readMeasurePrefs, useMeasureStore } from "@/views/measure/measureStore";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import type { MeasurementResultMessage } from "@/ws/protocol";

const huDict = JSON.parse(
  fs.readFileSync(path.resolve(__dirname, "../../i18n/gui/hu.json"), "utf8")
) as Record<string, string>;

function makeFreqGrid(perOct = 24): number[] {
  const n = Math.round(Math.log2(20000 / 20) * perOct);
  const out: number[] = [];
  for (let i = 0; i <= n; i++) {
    out.push(20 * Math.pow(2, i / perOct));
  }
  return out;
}

function makeResult(overrides: Partial<MeasurementResultMessage> = {}): MeasurementResultMessage {
  const freqs = makeFreqGrid(24);
  const flat = freqs.map((_, i) => -2 + Math.sin(i * 0.4) * 3);
  return {
    type: "measurement_result",
    freqs,
    measured_dbs: flat,
    measured_raw_dbs: flat,
    target_dbs: freqs.map(() => 0),
    corrected_dbs: freqs.map(() => 0),
    bands: [],
    preamp_db: 0,
    snr_db: 32,
    avg_dev_before: 2.5,
    avg_dev_after: 0.8,
    point_count: 1,
    channel: "mono",
    human_summary_hu: "Próba mérés.",
    human_summary_en: "Sample measurement.",
    ...overrides,
  };
}

describe("MeasureStage – tanács a mérési görbénél", () => {
  let host: HTMLDivElement;
  let root: Root;

  beforeEach(() => {
    (globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT: boolean }).IS_REACT_ACT_ENVIRONMENT = true;
    (window as unknown as { AQ_I18N: Record<string, Record<string, string>> }).AQ_I18N = { hu: huDict };
    localStorage.clear();

    // jsdom pótlások a grafikonhoz és media queryhez
    window.matchMedia = vi.fn().mockImplementation((query: string) => ({
      matches: false,
      media: query,
      onchange: null,
      addEventListener: vi.fn(),
      removeEventListener: vi.fn(),
      addListener: vi.fn(),
      removeListener: vi.fn(),
      dispatchEvent: vi.fn(),
    }));
    (globalThis as unknown as { ResizeObserver: unknown }).ResizeObserver = class {
      observe() {}
      unobserve() {}
      disconnect() {}
    };
    HTMLCanvasElement.prototype.getContext = vi.fn().mockReturnValue(null);

    useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
    useDspStore.setState({ caps: ["room_analysis"] });
    useMeasureStore.setState({
      page: "analysis",
      view: "response",
      displaySmoothing: "var",
      hideUnsmoothedHint: false,
    });
    useToolsStore.setState((s) => ({
      room: {
        ...s.room,
        eqMode: "both",
        result: makeResult({ snr_db: 32 }),
        points: [{ id: 1, name: "1. pont", snr_db: 32, has_ir: false }],
        pointCount: 1,
        loadedFromFile: false,
        pointsSyncing: false,
      },
    }));

    host = document.createElement("div");
    document.body.appendChild(host);
    root = createRoot(host);
  });

  afterEach(() => {
    act(() => root.unmount());
    host.remove();
  });

  const renderStage = () => {
    act(() => root.render(<MeasureStage />));
  };

  it("19,9 dB SNR-nél mutatja a jel-zaj tanácsot (bezáró nélkül), 20 dB-nél és hiányzó snr_db-nél nem", () => {
    useToolsStore.setState((s) => ({ room: { ...s.room, result: makeResult({ snr_db: 19.9 }) } }));
    renderStage();
    const snrRow = host.querySelector('[data-testid="meas-advice-snr"]');
    expect(snrRow).not.toBeNull();
    expect(snrRow?.getAttribute("role")).toBe("status");
    expect(snrRow?.textContent).toContain("19.9 dB");
    expect(snrRow?.querySelector("button")).toBeNull();

    // 20 dB -> nem látszik
    act(() => {
      useToolsStore.setState((s) => ({ room: { ...s.room, result: makeResult({ snr_db: 20 }) } }));
    });
    expect(host.querySelector('[data-testid="meas-advice-snr"]')).toBeNull();

    // hiányzó snr_db -> nem látszik
    act(() => {
      const r = makeResult();
      delete (r as unknown as Record<string, unknown>).snr_db;
      useToolsStore.setState((s) => ({ room: { ...s.room, result: r } }));
    });
    expect(host.querySelector('[data-testid="meas-advice-snr"]')).toBeNull();
  });

  it("alacsony SNR + Nincs simítás együtt: csak a jel-zaj sor látszik (egyszerre max egy)", () => {
    useMeasureStore.setState({ displaySmoothing: "none", hideUnsmoothedHint: false });
    useToolsStore.setState((s) => ({ room: { ...s.room, result: makeResult({ snr_db: 13 }) } }));
    renderStage();
    expect(host.querySelector('[data-testid="meas-advice-snr"]')).not.toBeNull();
    expect(host.querySelector('[data-testid="meas-advice-smooth"]')).toBeNull();
  });

  it("Nincs simításnál a gomb Változóra vált és eltünteti a sort", () => {
    useMeasureStore.setState({ displaySmoothing: "none", hideUnsmoothedHint: false });
    renderStage();
    const row = host.querySelector('[data-testid="meas-advice-smooth"]');
    expect(row).not.toBeNull();
    expect(row?.getAttribute("role")).toBe("status");

    const varBtn = host.querySelector('[data-testid="btn-meas-advice-var"]') as HTMLButtonElement | null;
    expect(varBtn).not.toBeNull();
    act(() => {
      varBtn!.click();
    });
    expect(useMeasureStore.getState().displaySmoothing).toBe("var");
    expect(host.querySelector('[data-testid="meas-advice-smooth"]')).toBeNull();
  });

  it("bezárás után eltűnik, és új betöltésnél (readMeasurePrefs) sem jön vissza", () => {
    useMeasureStore.setState({ displaySmoothing: "none", hideUnsmoothedHint: false });
    renderStage();
    const closeBtn = host.querySelector('[data-testid="btn-meas-advice-close"]') as HTMLButtonElement | null;
    expect(closeBtn).not.toBeNull();
    expect(closeBtn?.getAttribute("aria-label")).toBeTruthy();

    act(() => {
      closeBtn!.click();
    });
    expect(host.querySelector('[data-testid="meas-advice-smooth"]')).toBeNull();
    expect(useMeasureStore.getState().hideUnsmoothedHint).toBe(true);
    expect(readMeasurePrefs().hideUnsmoothedHint).toBe(true);
  });

  it("zárolt simításnál (ellenőrző mérés vagy nyers görbe nélküli szobagörbe) a b) sor nem jelenik meg", () => {
    useMeasureStore.setState({ displaySmoothing: "none", hideUnsmoothedHint: false });
    // 1. Ellenőrző mérés (verify_point_count + verify_measured_dbs jelen van)
    const freqs = makeFreqGrid(24);
    useToolsStore.setState((s) => ({
      room: {
        ...s.room,
        result: makeResult({ verify_point_count: 1, verify_measured_dbs: freqs.map(() => -1) }),
      },
    }));
    renderStage();
    expect(host.querySelector('[data-testid="meas-advice-smooth"]')).toBeNull();

    // 2. Szobagörbe nyers görbe nélkül (hasResponseRaw === false)
    act(() => {
      const noRaw = makeResult();
      delete noRaw.measured_raw_dbs;
      useToolsStore.setState((s) => ({ room: { ...s.room, result: noRaw } }));
    });
    expect(host.querySelector('[data-testid="meas-advice-smooth"]')).toBeNull();
  });
});
