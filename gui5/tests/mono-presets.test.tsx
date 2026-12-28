import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { MonoPanel } from "@/views/sound/modules/MonoPanel";
import { SubsonicPanel } from "@/views/sound/modules/SubsonicPanel";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

describe("Mono panel: javasolt beállítások, szűrőmód és futó állapot", () => {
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
    useDspStore.setState({
      modules: { ...useDspStore.getState().modules, mono: true },
      monoBass: { subsonicHz: 0, amount: 0, freqHz: 100, mode: 0, subMode: 0 },
      monoRuntime: null,
      monoPresetPrev: null,
    });
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    vi.useRealTimers();
    vi.restoreAllMocks();
  });

  /** A két panel együtt: a mélyvágás 2026-12-28 óta külön sor. */
  const Ketto = () => (
    <>
      <MonoPanel />
      <SubsonicPanel />
    </>
  );
  const q = (id: string) => container.querySelector<HTMLElement>(`[data-testid="${id}"]`);
  const click = (id: string) => act(() => q(id)?.click());
  const pressed = (id: string) => q(id)?.getAttribute("aria-pressed");
  const spy = () => vi.spyOn(wsSession, "sendEngineMessage").mockReturnValue(true);
  const engineState = (monoBass: Record<string, number>) =>
    act(() => useDspStore.getState().ingestServerMessage({ type: "state", monoBass } as never));
  const base = { subsonicHz: 20, amount: 100, freqHz: 100, mode: 1, subMode: 1 };

  it("a javasolt beállítás a módot is küldi, a mélyvágást nem állítja, és csak az egyező aktív", () => {
    const send = spy();
    useDspStore.setState({ monoBass: { subsonicHz: 30, amount: 0, freqHz: 100, mode: 0, subMode: 1 } });
    act(() => root.render(<MonoPanel />));

    click("btn-mono-preset-linear");
    expect(send).toHaveBeenLastCalledWith({
      type: "set_mono",
      subsonic: 30,
      amount: 100,
      freq: 100,
      mode: 1,
      subMode: 1,
    });
    expect(pressed("btn-mono-preset-linear")).toBe("true");

    click("btn-mono-preset-vinyl");
    expect(useDspStore.getState().monoBass).toEqual({ subsonicHz: 30, amount: 100, freqHz: 150, mode: 0, subMode: 1 });
    expect(pressed("btn-mono-preset-vinyl")).toBe("true");
    expect(pressed("btn-mono-preset-linear")).toBe("false");

    // Azonos határ és keverés, de más mód: nem aktív
    click("seg-mono-mode-fir");
    expect(pressed("btn-mono-preset-vinyl")).toBe("false");
  });

  describe("az aktív javasolt beállításra kattintva vissza az előzőre (5.1.1)", () => {
    const start = { subsonicHz: 30, amount: 40, freqHz: 120, mode: 1, subMode: 0 };

    it("be, majd ki: visszajön a megnyomás előtti keverés, határ és mód (a mélyvágás nem változik)", () => {
      const send = spy();
      useDspStore.setState({ monoBass: { ...start } });
      act(() => root.render(<MonoPanel />));

      click("btn-mono-preset-music");
      expect(useDspStore.getState().monoBass).toEqual({ ...start, amount: 100, freqHz: 80, mode: 0 });
      expect(pressed("btn-mono-preset-music")).toBe("true");

      click("btn-mono-preset-music");
      expect(useDspStore.getState().monoBass).toEqual(start);
      expect(pressed("btn-mono-preset-music")).toBe("false");
      expect(send).toHaveBeenLastCalledWith({ type: "set_mono", subsonic: 30, amount: 40, freq: 120, mode: 1, subMode: 0 });
      expect(useDspStore.getState().monoPresetPrev).toBeNull();
    });

    it("A → B → B: a javasolt beállítás előtti állapot jön vissza, nem az A", () => {
      spy();
      useDspStore.setState({ monoBass: { ...start } });
      act(() => root.render(<MonoPanel />));

      click("btn-mono-preset-music");
      click("btn-mono-preset-linear");
      expect(useDspStore.getState().monoBass).toEqual({ ...start, amount: 100, freqHz: 100, mode: 1 });
      expect(pressed("btn-mono-preset-linear")).toBe("true");

      click("btn-mono-preset-linear");
      expect(useDspStore.getState().monoBass).toEqual(start);
    });

    it("kézi állítás után az aktív gombra kattintva 0 % keverés (a határ és a mód marad)", () => {
      spy();
      useDspStore.setState({ monoBass: { ...start } });
      act(() => root.render(<MonoPanel />));

      click("btn-mono-preset-vinyl");
      // kézi állítás: más mód, majd vissza ugyanarra → a gomb újra aktív, de a mentett előző elévült
      click("seg-mono-mode-fir");
      click("seg-mono-mode-iir");
      expect(pressed("btn-mono-preset-vinyl")).toBe("true");

      click("btn-mono-preset-vinyl");
      expect(useDspStore.getState().monoBass).toEqual({ ...start, amount: 0, freqHz: 150, mode: 0 });
      expect(pressed("btn-mono-preset-vinyl")).toBe("false");
    });

    it("ha a felület már aktív javasolt beállítással indult, a kattintás 0 % keverést ad", () => {
      spy();
      useDspStore.setState({ monoBass: { subsonicHz: 0, amount: 100, freqHz: 80, mode: 0, subMode: 0 } });
      act(() => root.render(<MonoPanel />));
      expect(pressed("btn-mono-preset-music")).toBe("true");

      // A (indulási) → B → B: az indulási A nem „megnyomás előtti” állapot, ezért 0 %
      click("btn-mono-preset-vinyl");
      click("btn-mono-preset-vinyl");
      expect(useDspStore.getState().monoBass).toEqual({ subsonicHz: 0, amount: 0, freqHz: 150, mode: 0, subMode: 0 });
    });
  });

  it("a mélyvágás módja a subMode mezőben megy ki", () => {
    const send = spy();
    act(() => root.render(<Ketto />));
    click("seg-sub-mode-fir");
    expect(send).toHaveBeenLastCalledWith(expect.objectContaining({ type: "set_mono", mode: 0, subMode: 1 }));
  });

  it("futásidejű mezők nélkül átvételre vár, nem ír FIR-hibát; velük a futó módot és a késleltetést", () => {
    spy();
    act(() => root.render(<Ketto />));
    engineState(base);
    for (const id of ["status-sub-mode", "status-mono-mode"]) {
      expect(q(id)?.textContent).toContain("Átvételre vár");
      expect(q(id)?.textContent).not.toContain("nem indult el");
    }

    engineState({ ...base, modeActive: 1, subModeActive: 1, latencyMs: 78.29, subLatencyMs: 155.25 });
    expect(q("status-mono-mode")?.textContent).toContain("késleltetés: 78 ms");
    expect(q("status-sub-mode")?.textContent).toContain("késleltetés: 155 ms");
    expect(container.textContent).not.toContain("nem indult el");

    // Átvett FIR beállítás mellett IIR fut: a FIR nem indult el vagy leállt
    engineState({ ...base, modeActive: 0, subModeActive: 1, latencyMs: 0, subLatencyMs: 155.25 });
    expect(q("status-mono-mode")?.textContent).toContain("A FIR-szűrő nem indult el, vagy leállt");
    expect(q("status-sub-mode")?.textContent).not.toContain("nem indult el");

    // A mélyvágásnál ugyanez
    engineState({ ...base, modeActive: 1, subModeActive: 0, latencyMs: 78.29, subLatencyMs: 0 });
    expect(q("status-sub-mode")?.textContent).toContain("A FIR-szűrő nem indult el, vagy leállt");
    expect(container.textContent).not.toContain("túlterhelés");

    // Beállításváltás után a régi futásidejű adat nem marad kint
    click("seg-sub-mode-iir");
    expect(q("status-sub-mode")?.textContent).toContain("Átvételre vár");
  });

  it("kikapcsolt mélyvágás és Mono mellett nincs állapotsor", () => {
    spy();
    useDspStore.setState({ modules: { ...useDspStore.getState().modules, mono: false } });
    act(() => root.render(<Ketto />));
    engineState({ ...base, subsonicHz: 0, modeActive: 1, subModeActive: 0, latencyMs: 0, subLatencyMs: 0 });
    expect(q("status-sub-mode")).toBeNull();
    expect(q("status-mono-mode")).toBeNull();
  });

  it("régebbi motornál (nincs mód mező) nincs módválasztó, és a set_mono mód nélkül megy", () => {
    const send = spy();
    act(() => root.render(<Ketto />));
    engineState({ subsonicHz: 0, amount: 0, freqHz: 100 });
    expect(q("seg-mono-mode")).toBeNull();
    expect(q("seg-sub-mode")).toBeNull();
    expect(q("btn-mono-preset-linear")).toBeNull();
    click("btn-mono-preset-music");
    expect(send).toHaveBeenLastCalledWith({ type: "set_mono", subsonic: 0, amount: 100, freq: 80 });
  });

  it("amíg nincs adat, a panel get_state-tel kérdez rá; ha nincs mit kiírni, nem", () => {
    vi.useFakeTimers();
    const send = spy();
    useDspStore.setState({ modules: { ...useDspStore.getState().modules, mono: false } });
    act(() => root.render(<Ketto />));
    act(() => void vi.advanceTimersByTime(5000));
    expect(send).not.toHaveBeenCalled();

    act(() => useDspStore.getState().setMono({ subsonicHz: 20 }));
    send.mockClear();
    act(() => void vi.advanceTimersByTime(2100));
    expect(send.mock.calls.map((c) => c[0])).toEqual([{ type: "get_state" }, { type: "get_state" }]);
  });
});
