/**
 * Hangszóróvédelem: a Kimenetek panel aktív keresztváltónál kiírja, mikor juthat teljes sávú hang a magassugárzóra;
 * független zónáknál nem. A valódi panel és a valódi tároló fut.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { OutputsPanel } from "@/views/sound/modules/OutputsPanel";
import type { MultiOutOutput, MultiOutStatus } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const INITIAL_DSP = useDspStore.getState();
const out = (band: number): MultiOutOutput => ({ sink: "kartya", band, gain: 0, delay: 0, invert: false, enabled: true });
const status = (mode: MultiOutStatus["mode"], enabled: boolean): MultiOutStatus => ({
  enabled,
  mode,
  slope: 24,
  crossovers: [2000],
  outputs: [out(0), out(1)],
});

let container: HTMLDivElement;
let root: Root;
const warn = () => container.querySelector('[data-testid="mo-xover-warn"]');
const show = (mo: MultiOutStatus) =>
  act(() => {
    useDspStore.setState({ multiout: mo });
    root.render(<OutputsPanel />);
  });

beforeAll(() => {
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
});

beforeEach(() => {
  useDspStore.setState(INITIAL_DSP, true);
  useAppStore.setState({ lang: "hu", activeTargetId: "local", connectionPhase: "connected" });
  vi.spyOn(wsSession, "sendEngineMessage").mockReturnValue(true);
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
  vi.restoreAllMocks();
});

describe("Hangszóróvédelem: figyelmeztetés a keresztváltó mellett", () => {
  it("keresztváltónál látszik, bekapcsolás előtt is", () => {
    show(status("crossover", false));
    expect(warn()?.textContent).toContain("védőkondenzátort");
    show(status("crossover", true));
    expect(warn()).not.toBeNull();
  });
  it("független zónáknál nincs", () => {
    show(status("zones", true));
    expect(warn()).toBeNull();
  });
});
