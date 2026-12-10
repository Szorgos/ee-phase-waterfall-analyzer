import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { CrossfeedPanel } from "@/views/sound/modules/CrossfeedPanel";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

describe("Crossfeed: az aktív javasolt beállításra kattintva vissza az előzőre (5.1.1)", () => {
  let container: HTMLDivElement;
  let root: Root;

  beforeAll(() => {
    const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(code, sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  });

  // „Egyéni” kiinduló állapot: egyik javasolt beállítás sem aktív
  const custom = { fcut: 820, feed: 6 };

  beforeEach(() => {
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    useAppStore.setState({ lang: "hu" });
    useDspStore.setState({
      modules: { ...useDspStore.getState().modules, crossfeed: true },
      crossfeed: { ...custom },
      crossfeedPreset: 3,
      crossfeedPresetPrev: null,
    });
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    vi.restoreAllMocks();
  });

  const q = (id: string) => container.querySelector<HTMLElement>(`[data-testid="${id}"]`);
  const click = (id: string) => act(() => q(id)?.click());
  const pressed = (id: string) => q(id)?.getAttribute("aria-pressed");
  const spy = () => vi.spyOn(wsSession, "sendEngineMessage").mockReturnValue(true);
  const cf = () => {
    const s = useDspStore.getState();
    return { ...s.crossfeed, preset: s.crossfeedPreset };
  };
  const setNumber = (id: string, value: string) => {
    const el = q(id) as HTMLInputElement;
    const setter = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!;
    act(() => {
      setter.call(el, value);
      el.dispatchEvent(new Event("input", { bubbles: true }));
    });
  };

  it("be, majd ki: visszajön a megnyomás előtti határ és erősség, „Egyéni” jelöléssel; a modul BE/KI nem változik", () => {
    const send = spy();
    act(() => root.render(<CrossfeedPanel />));

    click("btn-cf-preset-1");
    expect(cf()).toEqual({ fcut: 650, feed: 9.5, preset: 1 });
    expect(pressed("btn-cf-preset-1")).toBe("true");

    click("btn-cf-preset-1");
    expect(cf()).toEqual({ ...custom, preset: 3 });
    expect(pressed("btn-cf-preset-1")).toBe("false");
    expect(send).toHaveBeenLastCalledWith({ type: "set_crossfeed", fcut: 820, feed: 6, preset: 3 });
    expect(send.mock.calls.some((c) => (c[0] as { type: string }).type === "set_module")).toBe(false);
    expect(useDspStore.getState().modules.crossfeed).toBe(true);
    expect(useDspStore.getState().crossfeedPresetPrev).toBeNull();
  });

  it("A → B → B: a javasolt beállítás előtti állapot jön vissza, nem az A", () => {
    spy();
    act(() => root.render(<CrossfeedPanel />));

    click("btn-cf-preset-0");
    click("btn-cf-preset-2");
    expect(cf()).toEqual({ fcut: 600, feed: 3.5, preset: 2 });
    expect(pressed("btn-cf-preset-0")).toBe("false");

    click("btn-cf-preset-2");
    expect(cf()).toEqual({ ...custom, preset: 3 });
  });

  it("kézi állítás után a mentés elévül: az aktív gombra kattintva az értékek maradnak, a jelölés „Egyéni”", () => {
    spy();
    act(() => root.render(<CrossfeedPanel />));

    click("btn-cf-preset-1");
    // kézi állítás: más határ, majd a Meier értékei újra a javasolt gombbal
    setNumber("input-cf-fcut", "900");
    expect(cf()).toEqual({ fcut: 900, feed: 9.5, preset: 3 });
    expect(useDspStore.getState().crossfeedPresetPrev).toBeNull();

    click("btn-cf-preset-1");
    expect(cf()).toEqual({ fcut: 650, feed: 9.5, preset: 1 });
    click("btn-cf-preset-1");
    // a kézi 900 Hz-es állapot lett a „megnyomás előtti”
    expect(cf()).toEqual({ fcut: 900, feed: 9.5, preset: 3 });
  });

  it("ismeretlen előző állapot (aktív javasolt beállítással indult): az értékek maradnak, a jelölés „Egyéni”", () => {
    const send = spy();
    useDspStore.setState({ crossfeed: { fcut: 700, feed: 4.5 }, crossfeedPreset: 0 });
    act(() => root.render(<CrossfeedPanel />));
    expect(pressed("btn-cf-preset-0")).toBe("true");

    click("btn-cf-preset-0");
    expect(cf()).toEqual({ fcut: 700, feed: 4.5, preset: 3 });
    for (const id of ["btn-cf-preset-0", "btn-cf-preset-1", "btn-cf-preset-2"]) expect(pressed(id)).toBe("false");
    expect(send).toHaveBeenLastCalledWith({ type: "set_crossfeed", fcut: 700, feed: 4.5, preset: 3 });
    expect(useDspStore.getState().modules.crossfeed).toBe(true);
  });
});
