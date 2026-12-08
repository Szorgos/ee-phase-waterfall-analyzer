import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { MonoPanel } from "@/views/sound/modules/MonoPanel";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

describe("Mono panel: javasolt beállítások", () => {
  let container: HTMLDivElement;
  let root: Root;

  beforeAll(() => {
    const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(code, sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  });

  beforeEach(() => {
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    useAppStore.setState({ lang: "hu" });
    useDspStore.setState({ monoBass: { subsonicHz: 0, amount: 0, freqHz: 100 } });
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    vi.restoreAllMocks();
  });

  const btn = (id: string) => container.querySelector<HTMLButtonElement>(`[data-testid="btn-mono-preset-${id}"]`);

  it("a gomb mindhárom értéket elküldi a motornak, és csak az egyező beállítás aktív", () => {
    const sendSpy = vi.spyOn(wsSession, "sendEngineMessage").mockReturnValue(true);
    act(() => root.render(<MonoPanel />));

    expect(btn("music")?.textContent).toContain("Zenehallgatás");
    expect(btn("vinyl")?.textContent).toContain("Bakelit");
    expect(btn("music")?.getAttribute("aria-pressed")).toBe("false");
    expect(btn("vinyl")?.getAttribute("aria-pressed")).toBe("false");

    act(() => btn("vinyl")?.click());
    expect(sendSpy).toHaveBeenLastCalledWith(
      expect.objectContaining({ type: "set_mono", subsonic: 25, amount: 100, freq: 150 })
    );
    expect(useDspStore.getState().monoBass).toEqual({ subsonicHz: 25, amount: 100, freqHz: 150 });
    expect(btn("vinyl")?.getAttribute("aria-pressed")).toBe("true");
    expect(btn("music")?.getAttribute("aria-pressed")).toBe("false");

    act(() => btn("music")?.click());
    expect(useDspStore.getState().monoBass).toEqual({ subsonicHz: 15, amount: 100, freqHz: 80 });
    expect(btn("music")?.getAttribute("aria-pressed")).toBe("true");

    // Kézi állítás után egyik javasolt beállítás sem aktív
    act(() => useDspStore.getState().setMono({ freqHz: 90 }));
    expect(btn("music")?.getAttribute("aria-pressed")).toBe("false");
    expect(btn("vinyl")?.getAttribute("aria-pressed")).toBe("false");
  });
});
