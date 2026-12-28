/**
 * A Mélyvágás külön sora a DSP-láncban (a tulajdonos, 2026-12-28: „Igen, külön sort”). A valódi Hangzás-panel, tároló és
 * jelút fut; csak a motor válaszait adja a teszt.
 */
import { act, type ReactNode } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

type Msg = { type: string; [k: string]: unknown };
const sent: Msg[] = [];

vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: { type: string }) => {
    sent.push(msg);
    return true;
  },
  sendEngineBinary: () => true,
  subscribeSpectrum: () => () => {},
  subscribeEqResponse: () => () => {},
  getLastSpectrum: () => null,
  getLastEqResponse: () => null,
}));

import type { PresetsDoc } from "@/dsp/presets";
import { currentHelpState, stateSummary } from "@/help/aiCopy";
import { goToPlace, HELP_PLACES } from "@/help/places";
import { HELP_TOPICS } from "@/help/topics";
import { useAppStore } from "@/store/appStore";
import { flushPendingPresetEdits, useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { useInspectorDockStore } from "@/store/inspectorDockStore";
import { DspCard, STORAGE_NP_DSP_OPEN } from "@/views/nowplaying/DspCard";
import { SaveProfileDialog } from "@/views/sound/ProfileChainUi";
import { buildSoundViewSlots } from "@/views/SoundView";
import { loadI18nAndRo } from "./measureHarness";

const OFF = {
  eq: false, convolver: false, loudness: false, magic: false, crossfeed: false, stereo: false, bass: false, mono: false,
  autogain: false, limiter: false, outstage: false,
};
/** A tulajdonos esete: Mono kikapcsolva, a 20 Hz-es FIR mélyvágás fut, 264 ms késéssel. */
const FUT = {
  subsonicHz: 20, amount: 0, freqHz: 100, mode: 0, subMode: 1, modeActive: 0, subModeActive: 1, latencyMs: 0, subLatencyMs: 264.3,
};

let host: HTMLDivElement;
let root: Root;
const dsp = () => useDspStore.getState();
const q = <T extends HTMLElement = HTMLElement>(id: string) => document.querySelector<T>(`[data-testid="${id}"]`);
const kapcsolo = (id: string) => host.querySelector<HTMLButtonElement>(`[data-dsp-switch="${id}"]`);
const be = (id: string) => kapcsolo(id)?.getAttribute("aria-checked");
const katt = (el: Element | null | undefined) => {
  expect(el).toBeTruthy();
  act(() => (el as HTMLElement).click());
};
const nyit = (id: string) => katt(document.getElementById(`dsp-name-${id}`));
const render = (n: ReactNode) => act(() => root.render(n));
const panel = () => render(<div>{buildSoundViewSlots().inspector}</div>);
const motor = (over: Record<string, unknown>) => act(() => dsp().ingestServerMessage({ type: "state", reason: "sync", ...over } as never));
const monoKuldes = () => sent.filter((m) => m.type === "set_mono");
const aktiv = () => q("dsp-chain-status")!.textContent;

beforeAll(() => loadI18nAndRo());

beforeEach(() => {
  vi.useFakeTimers();
  localStorage.clear();
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
  useAppStore.setState({ connectionPhase: "connected", lang: "hu", masterBypass: false });
  useSystemStore.setState({ lastStatus: { type: "status", sr: 48000 } as never });
  useInspectorDockStore.setState({ dock: "end", isDrawer: false } as never);
  act(() => dsp().resetEngineState());
  useDspStore.setState({
    hasEngineState: true, caps: ["subsonic_1hz", "profile_chain"], editZone: 0, modules: { ...OFF }, selectedModule: "eq", moduleParamsOpen: false,
    monoBass: { subsonicHz: 0, amount: 0, freqHz: 100, mode: 0, subMode: 0 }, monoRuntime: null, monoPresetPrev: null, multiout: null,
    presetsDoc: { version: 1, active: null, presets: {} }, chainOwner: null,
  });
  sent.length = 0;
});

afterEach(() => {
  act(() => vi.runOnlyPendingTimers());
  act(() => root.unmount());
  host.remove();
  vi.useRealTimers();
});

describe("Mélyvágás: külön sor a DSP-láncban", () => {
  it("a motorban futó mélyvágás sora BE, a Mono KI, és a szám is számolja; a Mono sorában nincs róla felirat", () => {
    panel();
    motor({ modules: OFF, monoBass: FUT });
    const sorok = [...host.querySelectorAll("[data-dsp-row]")].map((e) => e.getAttribute("data-dsp-row"));
    expect(sorok[sorok.indexOf("mono") + 1]).toBe("subsonic");
    expect(document.getElementById("dsp-name-subsonic")!.textContent).toBe("Mélyvágás");
    expect(document.getElementById("dsp-name-mono")!.textContent).toBe("Mono");
    expect([be("mono"), be("subsonic")]).toEqual(["false", "true"]);
    expect(aktiv()).toBe("1 aktív");
    motor({ monoBass: { ...FUT, subsonicHz: 0, subLatencyMs: 0 } });
    expect(be("subsonic")).toBe("false");
    expect(aktiv()).toBe("0 aktív");
  });

  it("KI: 0 megy a motornak; BE: a legutóbbi frekvencia jön vissza, a mód és a Mono értékei nem változnak", () => {
    panel();
    motor({ modules: OFF, monoBass: { ...FUT, subsonicHz: 33, amount: 40, freqHz: 90 } });
    katt(kapcsolo("subsonic"));
    expect(monoKuldes()).toEqual([{ type: "set_mono", subsonic: 0, amount: 40, freq: 90, mode: 0, subMode: 1 }]);
    expect(be("subsonic")).toBe("false");
    // A motor megerősíti a 0-t: ettől sem vész el a 33 Hz
    motor({ monoBass: { ...FUT, subsonicHz: 0, amount: 40, freqHz: 90, subLatencyMs: 0 } });
    katt(kapcsolo("subsonic"));
    expect(monoKuldes().at(-1)).toEqual({ type: "set_mono", subsonic: 33, amount: 40, freq: 90, mode: 0, subMode: 1 });
    expect(be("subsonic")).toBe("true");
    // Nem létező motorüzenet nem megy ki
    expect(sent.some((m) => m.type.startsWith("set_module_"))).toBe(false);
  });

  it("a legutóbbi frekvencia újratöltés után is megmarad; ha nincs ilyen, 20 Hz", async () => {
    vi.resetModules();
    const elso = (await import("@/store/dspStore")).useDspStore;
    elso.setState({ caps: ["subsonic_1hz"] });
    elso.getState().setModuleEnabled("subsonic" as never, true);
    expect(monoKuldes().at(-1)).toMatchObject({ subsonic: 20 });
    elso.getState().setMono({ subsonicHz: 27 });
    elso.getState().setModuleEnabled("subsonic" as never, false);
    expect(monoKuldes().at(-1)).toMatchObject({ subsonic: 0 });

    vi.resetModules();
    const masodik = (await import("@/store/dspStore")).useDspStore;
    masodik.setState({ caps: ["subsonic_1hz"] });
    masodik.getState().setModuleEnabled("subsonic" as never, true);
    expect(monoKuldes().at(-1)).toMatchObject({ subsonic: 27 });
  });

  it("a Mono és a Mélyvágás egymástól függetlenül kapcsol", () => {
    panel();
    motor({ modules: { ...OFF, mono: true }, monoBass: FUT });
    expect(aktiv()).toBe("2 aktív");
    katt(kapcsolo("mono"));
    expect(sent).toEqual([{ type: "set_module_mono", val: 0 }]);
    expect([be("mono"), be("subsonic")]).toEqual(["false", "true"]);
    katt(kapcsolo("mono"));
    sent.length = 0;
    katt(kapcsolo("subsonic"));
    expect(monoKuldes()).toHaveLength(1);
    expect([be("mono"), be("subsonic")]).toEqual(["true", "false"]);
    expect(aktiv()).toBe("1 aktív");
  });

  it("kinyitva: frekvencia, mód és a motor által jelentett késleltetés; a Mono panelje csak a Monóról szól", () => {
    panel();
    motor({ modules: { ...OFF, mono: true }, monoBass: FUT });
    nyit("subsonic");
    const p = host.querySelector('[data-dsp-params="subsonic"]')!;
    for (const id of ["range-mono-subsonic", "input-mono-subsonic", "seg-sub-mode"]) expect(p.querySelector(`[data-testid="${id}"]`), id).not.toBeNull();
    expect(q("status-sub-mode")!.textContent).toContain("késleltetés: 264 ms");
    expect(p.textContent).toContain("24 dB/oktáves");
    expect(p.textContent).toContain("bakelithez");
    nyit("mono");
    const m = host.querySelector('[data-dsp-params="mono"]')!;
    expect(m.querySelector('[data-testid="seg-mono-mode"]')).not.toBeNull();
    expect(m.textContent).not.toMatch(/felüláteresztő|Vágási frekvencia/);
    expect(m.querySelector('[data-testid="input-mono-subsonic"], [data-testid="seg-sub-mode"]')).toBeNull();
  });

  it("kikapcsolva a frekvencia előre állítható: nem kapcsol be, a bekapcsoláskor megy ki", () => {
    panel();
    nyit("subsonic");
    const r = q<HTMLInputElement>("range-mono-subsonic")!;
    act(() => {
      Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(r, "28");
      r.dispatchEvent(new Event("input", { bubbles: true }));
    });
    act(() => void r.dispatchEvent(new Event("pointerup", { bubbles: true })));
    expect(monoKuldes()).toEqual([]);
    expect(be("subsonic")).toBe("false");
    expect(q("status-sub-mode")).toBeNull();
    katt(kapcsolo("subsonic"));
    expect(monoKuldes().at(-1)).toMatchObject({ subsonic: 28 });
  });

  it("a Mono „Eredeti” állásánál a panel kimondja, hogy a mélyvágás is kimarad", () => {
    panel();
    motor({ modules: { ...OFF, mono: true }, monoBass: FUT });
    nyit("subsonic");
    expect(q("subsonic-ab-note")).toBeNull();
    act(() => dsp().setModuleCompare("mono", true));
    expect(q("subsonic-ab-note")!.textContent).toBe("A Mono modul „Eredeti” állása most a mélyvágást is kihagyja.");
  });
});

describe("Mélyvágás: régebbi motor", () => {
  it("1 Hz-es lépés nélkül a legközelebbi ismert érték megy ki (a köztes értéket kikapcsolásnak venné)", () => {
    useDspStore.setState({ caps: [] });
    act(() => dsp().setMono({ subsonicHz: 33 }));
    panel();
    katt(kapcsolo("subsonic"));
    katt(kapcsolo("subsonic"));
    expect(monoKuldes().at(-1)).toMatchObject({ subsonic: 35 });
  });

  it("a módválasztó előtti motor csak bekapcsolt Mono mellett vág: a sor ezt mutatja, a BE a Monót is bekapcsolja", () => {
    useDspStore.setState({ caps: [] });
    panel();
    motor({ modules: OFF, monoBass: { subsonicHz: 20, amount: 0, freqHz: 100 } });
    expect(be("subsonic")).toBe("false");
    katt(kapcsolo("subsonic"));
    expect(sent.filter((m) => m.type === "set_module_mono")).toEqual([{ type: "set_module_mono", val: 1 }]);
    expect(be("subsonic")).toBe("true");
  });
});

describe("Mélyvágás: profil, jelút, súgó", () => {
  it("láncos profil betöltése átállítja a sort; a kapcsolás a profilba a változatlan `subsonicHz` mezőben mentődik", () => {
    const lanc = { v: 1, modules: { mono: 0 }, monoBass: { subsonicHz: 24, amount: 0, freqHz: 100 } };
    const doc = (active: string): PresetsDoc =>
      ({ version: 1, active, presets: {
        A: { kind: "manual", bands: [], preamp: 0, eqMode: 0, chain: lanc },
        B: { kind: "manual", bands: [], preamp: 0, eqMode: 0, chain: { ...lanc, monoBass: { ...lanc.monoBass, subsonicHz: 0 } } },
      } }) as unknown as PresetsDoc;
    panel();
    act(() => useDspStore.setState({ presetsDoc: doc("A"), chainOwner: "A" }));
    motor({ modules: OFF, monoBass: { ...FUT, subsonicHz: 24 } });
    expect(be("subsonic")).toBe("true");
    act(() => useDspStore.setState({ presetsDoc: doc("B"), chainOwner: "B" }));
    motor({ modules: OFF, monoBass: { ...FUT, subsonicHz: 0 } });
    expect(be("subsonic")).toBe("false");

    katt(kapcsolo("subsonic"));
    act(() => flushPendingPresetEdits());
    const ment = sent.filter((m) => m.type === "save_presets").at(-1)!;
    const p = (JSON.parse(ment.data as string) as PresetsDoc).presets as unknown as Record<string, { chain: Record<string, unknown> }>;
    expect(p.B!.chain).toEqual({ v: 1, modules: { mono: 0 }, monoBass: { subsonicHz: 24, amount: 0, freqHz: 100 } });
    expect(p.A!.chain).toEqual(lanc);
  });

  it("a mentési ablak, a Most szól jelútja és az MI-segéd állapotlistája is felsorolja", () => {
    useDspStore.setState({ monoBass: { subsonicHz: 20, amount: 0, freqHz: 100, mode: 0, subMode: 1 } });
    render(<SaveProfileDialog open onOpenChange={() => {}} initialName="x" onSubmit={() => {}} />);
    expect(q("chain-active-modules")!.textContent).toBe("Mélyvágás");
    localStorage.setItem(STORAGE_NP_DSP_OPEN, "0");
    render(<DspCard key="csuk" />);
    expect(q("cover-state-badge")!.textContent).toBe("Mélyvágás");
    localStorage.setItem(STORAGE_NP_DSP_OPEN, "1");
    render(<DspCard key="nyit" />);
    expect(q("signal-path-card")!.textContent).toContain("1 aktív modul");
    expect(stateSummary(currentHelpState(), "hu").join("\n")).toContain("Bekapcsolt modulok: Mélyvágás");
  });

  it("a súgó mélyvágás-cikke a Mélyvágás sorát nyitja, a Monóé a Monóét", () => {
    panel();
    const cikk = (HELP_TOPICS as Record<string, string>)["module.subsonic"]!;
    act(() => goToPlace(HELP_PLACES[cikk]!));
    expect(host.querySelector('[data-dsp-params="subsonic"]')).not.toBeNull();
    act(() => goToPlace(HELP_PLACES[HELP_TOPICS["module.mono"]]!));
    expect(host.querySelector('[data-dsp-params="mono"]')).not.toBeNull();
  });
});
