/**
 * A profilok áttekinthető listája (a tulajdonos kérése, 2026-12-28): típus a tartalomból, ABC-sorrend betűfejlécekkel,
 * típusszűrő darabszámmal, ugyanaz a sorrend a többi profilválasztóban, a mentett dokumentum sorrendje nem változik.
 */
import { act, type ReactNode } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { AutoProfileDialog } from "@/components/dialogs/AutoProfileDialog";
import type { PresetEntry } from "@/dsp/presets";
import { profileInitial, profileMatchesFilter, profileType, sortProfileNames } from "@/dsp/profileList";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useQuickProfiles } from "@/store/quickProfilesStore";
import { useSystemStore } from "@/store/systemStore";
import { DeviceTab } from "@/views/settings/DeviceTab";
import { ProfileToolbar } from "@/views/sound/ProfileToolbar";
import * as wsSession from "@/ws/session";
import { loadI18nAndRo } from "./measureHarness";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const band = { type: 1, mode: 0, slope: 0, freq: 100, gain: 3, q: 1, width: 4 };
const eq = (over: Partial<PresetEntry> = {}): PresetEntry => ({ kind: "manual", bands: [band], preamp: 0, ...over });
const ir = (over: Partial<PresetEntry> = {}): PresetEntry => ({ kind: "ir", bands: [], ir: { id: "a1" }, ...over });

let host: HTMLDivElement;
let root: Root;
const q = <E extends HTMLElement = HTMLElement>(id: string) => document.querySelector<E>(`[data-testid="${id}"]`);
const click = (el: Element | null) => act(() => (el as HTMLElement).click());
const render = (n: ReactNode) => act(() => root.render(n));
const rows = () => [...document.querySelectorAll<HTMLElement>('[role="option"]')];
const names = () => rows().map((r) => r.dataset.presetName);

function setup(presets: Record<string, PresetEntry>, active: string | null) {
  act(() => {
    useDspStore.setState({
      hasEngineState: true,
      presetsDoc: { version: 1, active, presets },
      bands: active ? presets[active]!.bands : [],
    });
  });
}

beforeAll(() => loadI18nAndRo());
beforeEach(() => {
  localStorage.clear();
  vi.spyOn(wsSession, "sendEngineMessage").mockImplementation(() => true);
  useAppStore.setState({ connectionPhase: "connected", lang: "hu" });
  useQuickProfiles.setState({ speaker: null, headphone: null });
  host = document.body.appendChild(document.createElement("div"));
  root = createRoot(host);
});
afterEach(() => {
  act(() => root.unmount());
  host.remove();
  act(() => useSystemStore.getState().closeModal());
  vi.restoreAllMocks();
});

describe("a profil típusa a tartalmából", () => {
  it("sávok, szűrőfájl és teljes lánc szerint", () => {
    expect(profileType(eq())).toBe("eq");
    expect(profileType(eq({ bands: [] }))).toBe("eq");
    expect(profileType(ir())).toBe("conv");
    // Szűrőprofilban maradt sáv nem szól: nem lesz tőle EQ
    expect(profileType(ir({ bands: [band] }))).toBe("conv");
    expect(profileType(eq({ ir: { id: "a1" } }))).toBe("both");
    expect(profileType(eq({ chain: { v: 1, modules: { eq: 1, convolver: 1 } } }))).toBe("both");
    expect(profileType(eq({ chain: { v: 1, modules: { eq: 0, convolver: 1 } } }))).toBe("conv");
    expect(profileType(eq({ bands: [{ ...band, type: 0 }], ir: { id: "a1" } }))).toBe("conv");
    const both = eq({ ir: { id: "a1" } });
    expect([profileMatchesFilter(both, "eq"), profileMatchesFilter(both, "conv")]).toEqual([true, true]);
    expect([profileMatchesFilter(ir(), "eq"), profileMatchesFilter(eq(), "conv")]).toEqual([false, false]);
  });
});

describe("sorrend és betűfejléc", () => {
  it("kis- és nagybetűtől függetlenül, a számok természetes sorrendben, a nyelv szabályai szerint", () => {
    expect(sortProfileNames(["b10", "Alma", "B2", "alma 2", "Zebra", "áfonya"], "hu")).toEqual([
      "áfonya", "Alma", "alma 2", "B2", "b10", "Zebra",
    ]);
    // Az ö a magyarban külön betű az o után, a svédben a z után áll
    expect(sortProfileNames(["Öreg", "Pad", "Olaj"], "hu")).toEqual(["Olaj", "Öreg", "Pad"]);
    expect(sortProfileNames(["Öreg", "Zebra", "Olaj"], "sv")).toEqual(["Olaj", "Zebra", "Öreg"]);
    expect(["áfonya", "Öreg", "7Hz", "(régi)", "日本"].map((n) => profileInitial(n, "hu"))).toEqual(["A", "Ö", "0–9", "#", "日"]);
  });
});

describe("a profilválasztó", () => {
  const mixed = (): Record<string, PresetEntry> => ({
    "Zeta IR": ir(),
    "beta 10": eq(),
    "Beta 2": eq({ bands: [] }),
    Vegyes: eq({ ir: { id: "a1" } }),
    Nappali: eq(),
    alfa: eq({ chain: { v: 1, modules: { eq: 1 } } }),
  });

  it("típusjel, ABC betűfejlécekkel, a Hangfal elöl; a dokumentum sorrendje marad", () => {
    setup(mixed(), "Nappali");
    act(() => useQuickProfiles.getState().setQuickProfile("speaker", "Nappali"));
    render(<ProfileToolbar />);
    click(q("select-preset"));
    expect(names()).toEqual(["Nappali", "alfa", "Beta 2", "beta 10", "Vegyes", "Zeta IR"]);
    expect([...document.querySelectorAll('[data-testid="preset-letter"]')].map((e) => e.textContent)).toEqual(["A", "B", "V", "Z"]);
    expect(rows().map((r) => r.querySelector('[data-testid="preset-type"]')!.textContent)).toEqual([
      "EQ", "EQ", "EQ", "EQ", "EQ + Convolver", "Convolver",
    ]);
    const label = (n: string) => rows().find((r) => r.dataset.presetName === n)!.getAttribute("aria-label")!;
    expect(label("Zeta IR")).toBe("Zeta IR, Convolver, Szűrőfájl");
    expect(label("Beta 2")).toContain("Beta 2, EQ, Nincs benne EQ-sáv");
    expect(label("alfa")).toContain("Teljes lánc");
    // Szűrőfájlos sorban nincs EQ-görbe
    expect(rows().at(-1)!.querySelector('[data-testid="preset-mini-curve"]')).toBeNull();
    expect(Object.keys(useDspStore.getState().presetsDoc.presets)).toEqual(Object.keys(mixed()));
  });

  it("a szűrők darabszáma és a keresés együtt működik; bezáráskor a szűrő alapra áll", () => {
    setup(mixed(), "Nappali");
    render(<ProfileToolbar />);
    click(q("select-preset"));
    const counts = () => ["all", "eq", "conv"].map((f) => q(`btn-preset-filter-${f}`)!.textContent);
    expect(counts()).toEqual(["Mind 6", "EQ 5", "Convolver 2"]);
    click(q("btn-preset-filter-conv"));
    expect(names()).toEqual(["Vegyes", "Zeta IR"]);
    expect(q("btn-preset-filter-conv")!.getAttribute("aria-pressed")).toBe("true");

    const input = q<HTMLInputElement>("input-preset-search")!;
    act(() => {
      Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(input, "eta");
      input.dispatchEvent(new Event("input", { bubbles: true }));
    });
    expect(counts()).toEqual(["Mind 3", "EQ 2", "Convolver 1"]);
    expect(names()).toEqual(["Zeta IR"]);
    // Üresen is az a profil szól, ami eddig: a betöltés a szűrt lista első találata
    act(() => input.dispatchEvent(new KeyboardEvent("keydown", { key: "Enter", bubbles: true })));
    expect(useDspStore.getState().presetsDoc.active).toBe("Zeta IR");

    click(q("select-preset"));
    expect(q("btn-preset-filter-all")!.getAttribute("aria-pressed")).toBe("true");
    expect(names()).toHaveLength(6);
  });

  it("104 profilnál nyitáskor az aktív sorra görget", () => {
    const many: Record<string, PresetEntry> = {};
    for (let i = 104; i >= 1; i--) many[`Profil ${i}`] = eq();
    setup(many, "Profil 100");
    render(<ProfileToolbar />);
    click(q("select-preset"));
    expect(names()).toContain("Profil 100");
    expect(q("profile-picker-listbox")!.getAttribute("aria-activedescendant")).toContain("-opt-99");
    expect(q("profile-picker-listbox")!.scrollTop).toBeGreaterThan(4000);
  });

  it("ugyanaz a sorrend az Eszköz lapon és az automatikus profilváltásnál", () => {
    setup(mixed(), "Nappali");
    const abc = ["alfa", "Beta 2", "beta 10", "Nappali", "Vegyes", "Zeta IR"];
    const values = (sel: HTMLSelectElement) => [...sel.options].map((o) => o.value).filter((v) => v in mixed());
    render(<DeviceTab />);
    const device = [...host.querySelectorAll("select")].find((s) => values(s).length > 0)!;
    expect(values(device)).toEqual(abc);
    render(<AutoProfileDialog />);
    act(() => useSystemStore.setState({ activeModal: "autoProfile" }));
    expect(values(q<HTMLSelectElement>("sel-autoprofile-headphones")!)).toEqual(abc);
  });
});
