/**
 * decrampLabels.test.tsx – a Decramp fokozatai a Beállításokban és az EQ-sávban ugyanabból a listából jönnek, és a
 * felirat a motor tényleges szorzóját mondja (`src/ee_dsp_lsp.cpp`, `Equalizer::decrampFactor`: 1 → x2, 2 → x3, 3 → x4).
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";

vi.mock("@/ws/session", () => ({
  sendEngineMessage: vi.fn(),
  getWsSession: vi.fn().mockReturnValue(null),
}));

import { EQ_DECRAMP_MODES } from "@/dsp/eqMath";
import { useAppStore } from "@/store/appStore";
import { decrampFactor } from "@/utils/upsampleStatus";
import { RateTab } from "@/views/settings/RateTab";
import { sendEngineMessage } from "@/ws/session";

(globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

let host: HTMLDivElement;
let root: Root;

describe("Decramp feliratok a Beállításokban", () => {
  beforeEach(() => {
    useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
    vi.mocked(sendEngineMessage).mockClear();
    host = document.createElement("div");
    document.body.appendChild(host);
    root = createRoot(host);
    act(() => root.render(<RateTab readOnly={false} />));
  });

  afterEach(() => {
    act(() => root.unmount());
    host.remove();
  });

  const select = () => host.querySelector<HTMLSelectElement>('[data-testid="ups-decramp-select"]')!;

  it("ugyanaz a lista, mint az EQ-sávban: Off / x2 / x3 / x4", () => {
    const opts = [...select().options].map((o) => ({ value: Number(o.value), label: o.text }));
    expect(opts).toEqual([...EQ_DECRAMP_MODES]);
    expect(opts.map((o) => o.label)).toEqual(["Off", "x2", "x3", "x4"]);
  });

  it("a felirat a tényleges szorzó 44,1 kHz-en, és a motor a hozzá tartozó értéket kapja", () => {
    for (const o of [...select().options].slice(1)) {
      expect(o.text).toBe(`x${decrampFactor(Number(o.value), 44100)}`);
    }
    act(() => {
      const el = select();
      Object.getOwnPropertyDescriptor(HTMLSelectElement.prototype, "value")!.set!.call(el, "2");
      el.dispatchEvent(new Event("change", { bubbles: true }));
    });
    expect(sendEngineMessage).toHaveBeenCalledWith(expect.objectContaining({ type: "set_decramp", val: 2 }));
  });
});