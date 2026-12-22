/**
 * H6: a „szól / nem szól” jelzés a saját kimenete kártyáján jelenik meg. A motor a `multiout.status.zones` elemeiben
 * a kimeneteket 1-től számozza (a 2–4. kimenet: `output` = 2, 3, 4; `include/pipewire_sink_node.hpp`,
 * `multiStatusJson`), a panel kártyái 0-tól indexeltek. A valódi panel és a valódi tároló fut.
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
import type { MultiOutStatus } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const INITIAL_DSP = useDspStore.getState();
const SZOL = "szól";
const NEM_SZOL = "nem szól";

// A motor válaszának alakja (valódi motorból, a diagnosztikai mezők nélkül): mindig a 2–4. kimenet három eleme jön
const status = (streaming: [boolean, boolean, boolean], underruns = [0, 0, 0]): MultiOutStatus => ({
  enabled: true,
  mode: "zones",
  slope: 24,
  crossovers: [80],
  outputs: ["", "dac_b", "dac_c"].map((sink, band) => ({ sink, band, gain: 0, delay: 0, invert: false, enabled: true })),
  zones: streaming.map((s, i) => ({ output: i + 2, target: `dac_${"bcd"[i]}`, streaming: s, underruns: underruns[i] })),
});

let container: HTMLDivElement;
let root: Root;
const card = (idx: number) => container.querySelector(`[data-testid="mo-card-${idx}"]`)?.textContent ?? "";
const show = (mo: MultiOutStatus) => {
  useDspStore.setState({ multiout: mo });
  act(() => root.render(<OutputsPanel />));
};

beforeAll(() => {
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8"), sandbox);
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

describe("H6: a kimenetek élő állapota a saját kártyájukon", () => {
  it("a 2. kimenet szól, a 3. nem: a jelzés a 2. és a 3. kártyán, a fő kimenetén nincs", () => {
    show(status([true, false, false]));
    expect(card(0)).not.toContain(SZOL);
    expect(card(1)).toContain(SZOL);
    expect(card(1)).not.toContain(NEM_SZOL);
    expect(card(2)).toContain(NEM_SZOL);
  });

  it("a 2. kimenet hiányzik, a 3. szól és kihagyott: a kihagyás is a 3. kártyán", () => {
    show(status([false, true, false], [0, 4, 0]));
    expect(card(1)).toContain(NEM_SZOL);
    expect(card(1)).not.toContain("4");
    expect(card(2)).toContain(SZOL);
    expect(card(2)).not.toContain(NEM_SZOL);
    expect(card(2)).toContain("4");
  });
});
