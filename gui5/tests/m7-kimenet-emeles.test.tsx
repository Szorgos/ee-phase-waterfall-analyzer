/**
 * M7 (végső teszt V2, S4-P10): a kimenetek erősítését és az út EQ emelését a kimenet saját limitere fogja vissza
 * (`include/multi_output.hpp`), kikapcsolt limiternél viszont a kimenet vághat. A felület ezt a meglévő `multiout`
 * állapotból írja ki.
 * A valódi panel, a valódi ablak és a valódi tároló fut; a WebSocket küldése van csak elfogva.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { multioutBoost } from "@/utils/multioutBoost";
import { OutputsPanel } from "@/views/sound/modules/OutputsPanel";
import { WayEqDialog } from "@/views/sound/WayEqDialog";
import type { MultiOutOutput, MultiOutStatus, WayEqBand } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const INITIAL_DSP = useDspStore.getState();

const band = (gain: number): WayEqBand => ({ type: "bell", freq: 100, gain, q: 1.4 });
const out = (patch: Partial<MultiOutOutput> = {}): MultiOutOutput => ({
  sink: "kartya",
  band: 0,
  gain: 0,
  delay: 0,
  invert: false,
  enabled: true,
  ...patch,
});
const status = (patch: Partial<MultiOutStatus> = {}): MultiOutStatus => ({
  enabled: true,
  mode: "crossover",
  slope: 24,
  crossovers: [80],
  outputs: [out({ band: 0 }), out({ band: 1 })],
  ...patch,
});

let container: HTMLDivElement;
let root: Root;
let sendSpy: ReturnType<typeof vi.spyOn<typeof wsSession, "sendEngineMessage">>;

const render = (node: React.ReactNode) => act(() => root.render(node));
const byId = (id: string) => document.querySelector(`[data-testid="${id}"]`) as HTMLElement | null;
const sentOfType = (type: string) =>
  sendSpy.mock.calls.map((c) => c[0] as { type: string } & Record<string, unknown>).filter((m) => m.type === type);
const setMo = (mo: MultiOutStatus) => act(() => useDspStore.setState({ multiout: mo }));

/** Beír egy értéket egy vezérelt mezőbe, ahogy a felhasználó tenné (a React az `input` eseményre figyel). */
function typeInto(el: HTMLInputElement, value: string) {
  const setter = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!;
  act(() => {
    setter.call(el, value);
    el.dispatchEvent(new Event("input", { bubbles: true }));
  });
}

const gainInput = (idx: number) =>
  container.querySelector(`[data-testid="mo-card-${idx}"] input[type="number"]`) as HTMLInputElement;

beforeAll(() => {
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
});

beforeEach(() => {
  useDspStore.setState(INITIAL_DSP, true);
  useAppStore.setState({ lang: "hu", activeTargetId: "local", connectionPhase: "connected" });
  sendSpy = vi.spyOn(wsSession, "sendEngineMessage").mockReturnValue(true);
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
  vi.restoreAllMocks();
});

describe("M7: a Kimenetek panel kiírja, ha a kimeneteken emelés van", () => {
  it("emelés nélkül nincs figyelmeztetés (0 dB és halkítás, vágó és 0 dB-es út EQ sáv)", () => {
    useDspStore.setState({
      multiout: status({
        outputs: [out({ band: 0, way: { on: true, bands: [band(-4), band(0)] } }), out({ band: 1, gain: -3 })],
      }),
    });
    render(<OutputsPanel />);
    expect(byId("panel-outputs")).not.toBeNull();
    expect(byId("mo-boost-warn")).toBeNull();
  });

  it("pozitív erősítés beírására megjelenik, 0 dB-re visszaírva eltűnik; csak set_multiout megy ki", () => {
    useDspStore.setState({ multiout: status() });
    render(<OutputsPanel />);
    expect(byId("mo-boost-warn")).toBeNull();

    typeInto(gainInput(1), "3");
    expect(sentOfType("set_multiout").at(-1)?.outputs).toMatchObject([{ gain: 0 }, { gain: 3 }]);
    const warn = byId("mo-boost-warn-gain");
    expect(warn?.textContent).toContain("limitere visszafogja");
    expect(warn?.textContent).toContain("vághat");
    expect(warn?.textContent).toContain("előerősítést");
    expect(byId("mo-boost-warn")?.getAttribute("role")).toBe("status");
    // Út EQ-emelés nincs, arról nem szól felirat
    expect(byId("mo-boost-warn-eq")).toBeNull();
    // A felirat nem küld semmit: a kiment üzenetek mind a meglévő típusok
    const types = new Set(sendSpy.mock.calls.map((c) => (c[0] as { type: string }).type));
    expect([...types].sort()).toEqual(["get_multiout", "set_multiout"]);

    typeInto(gainInput(1), "0");
    expect(byId("mo-boost-warn")).toBeNull();
  });

  it("független zónáknál is megjelenik a pozitív erősítésre (a zónának is saját limitere van)", () => {
    useDspStore.setState({ multiout: status({ mode: "zones", outputs: [out({ gain: 1.5 }), out()] }) });
    render(<OutputsPanel />);
    expect(byId("mo-boost-warn-gain")).not.toBeNull();
    expect(byId("mo-boost-warn-eq")).toBeNull();
  });

  it("út EQ-emelésnél megjelenik; kikapcsolt út EQ-nál és zóna módban (ahol az út EQ nem hat) nincs", () => {
    const way = { on: true, bands: [band(-2), band(2.5)] };
    useDspStore.setState({ multiout: status({ outputs: [out({ band: 0, way }), out({ band: 1 })] }) });
    render(<OutputsPanel />);
    const warn = byId("mo-boost-warn-eq");
    expect(warn?.textContent).toContain("EQ-emelés");
    expect(warn?.textContent).toContain("vághat");
    expect(byId("mo-boost-warn-gain")).toBeNull();

    setMo(status({ outputs: [out({ band: 0, way: { ...way, on: false } }), out({ band: 1 })] }));
    expect(byId("mo-boost-warn")).toBeNull();

    setMo(status({ mode: "zones", outputs: [out({ way }), out()] }));
    expect(byId("mo-boost-warn")).toBeNull();
  });

  it("erősítés és út EQ-emelés együtt: mindkét sor látszik", () => {
    useDspStore.setState({
      multiout: status({ outputs: [out({ band: 0, way: { on: true, bands: [band(6)] } }), out({ band: 1, gain: 6 })] }),
    });
    render(<OutputsPanel />);
    expect(byId("mo-boost-warn-gain")).not.toBeNull();
    expect(byId("mo-boost-warn-eq")).not.toBeNull();
  });

  it("csak azt jelzi, ami a motorban hat: kikapcsolt több kimenetnél és kikapcsolt kimenetnél nincs felirat", () => {
    const boosted = [out({ band: 0, way: { on: true, bands: [band(4)] } }), out({ band: 1, gain: 6 })];
    useDspStore.setState({ multiout: status({ enabled: false, outputs: boosted }) });
    render(<OutputsPanel />);
    expect(byId("mo-boost-warn")).toBeNull();

    // A 2. kimenet ki van kapcsolva (némítva megy), az 1.-n nincs emelés
    setMo(status({ outputs: [out({ band: 0 }), out({ band: 1, gain: 6, enabled: false, way: { on: true, bands: [band(4)] } })] }));
    expect(byId("mo-boost-warn")).toBeNull();

    // Bekapcsolva mindkettő számít
    setMo(status({ outputs: boosted }));
    expect(byId("mo-boost-warn-gain")).not.toBeNull();
    expect(byId("mo-boost-warn-eq")).not.toBeNull();
  });

  it("a szöveg a felület nyelvén jelenik meg; a többi nyelv is le van fordítva", () => {
    useDspStore.setState({ multiout: status({ outputs: [out({ gain: 2 }), out()] }) });
    useAppStore.setState({ lang: "en" });
    render(<OutputsPanel />);
    expect(byId("mo-boost-warn-gain")?.textContent).toContain("its limiter holds it back");
    for (const key of ["mo.boostWarnGain", "mo.boostWarnEq"]) {
      expect(window.AQ_I18N!.hu![key]).not.toBe(window.AQ_I18N!.en![key]);
      expect(window.AQ_I18N!.de![key]).not.toBe(window.AQ_I18N!.en![key]);
    }
  });
});

describe("M7: az út EQ ablak is kiírja az emelést", () => {
  it("vágó sávnál nincs felirat; emelést beírva megjelenik, és a set_way_eq a beírt sávval megy ki", () => {
    useDspStore.setState({
      multiout: status({ outputs: [out({ band: 0, way: { on: true, bands: [band(-3)] } }), out({ band: 1 })] }),
      wayEqOutputIndex: 0,
    });
    render(<WayEqDialog />);
    expect(byId("wayeq-dialog")).not.toBeNull();
    expect(byId("wayeq-boost-warn")).toBeNull();

    typeInto(byId("wayeq-gain-0") as HTMLInputElement, "3");
    expect(sentOfType("set_way_eq").at(-1)).toMatchObject({ output: 0, on: true, bands: [{ gain: 3 }] });
    expect(byId("wayeq-boost-warn")?.textContent).toContain("EQ-emelés");

    // Az út EQ kikapcsolva (A/B): az emelés nem hat, a felirat eltűnik
    act(() => byId("toggle-wayeq-enable")!.click());
    expect(byId("wayeq-boost-warn")).toBeNull();
  });

  it("kikapcsolt több kimenetnél az ablakban sincs felirat", () => {
    useDspStore.setState({
      multiout: status({ enabled: false, outputs: [out({ band: 0, way: { on: true, bands: [band(5)] } }), out({ band: 1 })] }),
      wayEqOutputIndex: 0,
    });
    render(<WayEqDialog />);
    expect(byId("wayeq-dialog")).not.toBeNull();
    expect(byId("wayeq-boost-warn")).toBeNull();
  });
});

describe("M7: a számítás a motor szabályait követi", () => {
  it("állapot nélkül és üres beállításnál nincs emelés", () => {
    expect(multioutBoost(null)).toEqual({ gain: false, wayEq: false });
    expect(multioutBoost(status())).toEqual({ gain: false, wayEq: false });
  });

  it("a motor forrásában az út EQ és a kimenet erősítése a kimenet saját limitere előtt hat", () => {
    // Ha ez a sorrend a motorban megváltozik, a feliratot is felül kell vizsgálni. A hatását a test_multiout méri.
    const read = (name: string) => fs.readFileSync(path.resolve(process.cwd(), "../include", name), "utf8");
    const src = read("multi_output.hpp");
    const block = src.slice(src.indexOf("void processBlock("), src.indexOf("static bool wayEqChanged("));
    // Keresztváltó: előbb az út EQ, utána az út kimeneti fokozata (erősítés és limiter)
    const wayEq = block.lastIndexOf("processWaySample(");
    expect(wayEq).toBeGreaterThan(-1);
    expect(block.indexOf("processStageRT(")).toBeGreaterThan(wayEq);
    // A kimenet erősítése a fokozat szorzója (nem a blokk végén szoroz); a kikapcsolt kimenet némítva megy
    expect(src).toMatch(/enabled\s*\?\s*outs_\[k\]\.gain\s*:\s*0\.0f/);
    expect(src).toMatch(/setPostGainRT\(outputGain\(k\)/);
    expect(block).not.toMatch(/\.gain\b/);
    // A fokozatban a szorzó a limiter előtt áll, kikapcsolt limiternél pedig a ±1,0-s vágás előtt
    const chain = read("aether_chain.hpp");
    const from = chain.indexOf("void runOutputStage(");
    const stage = chain.slice(from, chain.indexOf("\n    }\n", from));
    expect(stage.replace(/\/\/.*/g, "")).toMatch(/applyPostGain\([\s\S]*if \(limiterOn\)[\s\S]*limiter_\.process\([\s\S]*else[\s\S]*> 1\.0f/);
    // Az út EQ csak keresztváltó módban és bekapcsolva él
    expect(src).toMatch(/cfg_\.mode == Mode::Crossover\) && w\.on/);
  });
});
