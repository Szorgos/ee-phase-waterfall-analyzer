import fs from "node:fs";
import path from "node:path";
import { act, type ReactNode } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const sent: Array<{ type: string; [k: string]: unknown }> = [];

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

import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { DspChainInspector } from "@/views/sound/DspChainInspector";
import { EqHeaderControls } from "@/views/sound/EqHeaderControls";
import { EqInspectorPanel } from "@/views/sound/EqInspectorPanel";
import { preampOriginWord } from "@/views/sound/PreampControl";
import { loadI18nAndRo } from "./measureHarness";

/**
 * G2 (asztali újradizájn, Hangzás nézet): Preamp csúszka nélkül (kis érték, − / +, Auto), egy nézetben egyszer;
 * az EQ-fejléc 2. sora halk eszközgombokból áll; a DSP-láncban a bekapcsolt modul neve kiemelt.
 */

let container: HTMLDivElement;
let root: Root;

const render = (node: ReactNode) => act(() => root.render(node));
// a fejléc két menüjének tartalma a dokumentum törzsébe kerül (Popover), ezért ott is keresünk
const q = <T extends HTMLElement = HTMLElement>(id: string) =>
  container.querySelector<T>(`[data-testid="${id}"]`) ?? document.querySelector<T>(`[data-testid="${id}"]`);
const all = (id: string) => container.querySelectorAll(`[data-testid="${id}"]`);
const click = (el: Element | null) => {
  if (!el) throw new Error("nincs elem");
  act(() => (el as HTMLElement).click());
};
const lastPreamp = () => sent.filter((m) => m.type === "set_preamp").pop()?.val;

beforeEach(() => {
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
  sent.splice(0);
  useAppStore.setState({ connectionPhase: "connected" });
  useDspStore.setState({
    hasEngineState: true,
    bands: [],
    bandsR: [],
    eqSplit: false,
    preamp: 0,
    preampOrigin: "clean",
    stageMode: "curve",
    selectedModule: "eq",
    moduleParamsOpen: true,
    modules: { ...useDspStore.getState().modules, eq: true, limiter: false },
  });
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
});

describe("G2: Preamp csúszka nélkül", () => {
  it("a fejlécben egy sor: − gomb, számmező, + gomb, Auto; csúszka nincs benne", () => {
    render(<EqHeaderControls />);
    const grp = q("preamp-control")!;
    expect(grp).not.toBeNull();
    expect(grp.querySelector('input[type="range"]')).toBeNull();
    expect(grp.querySelector<HTMLInputElement>('[data-testid="input-preamp"]')?.type).toBe("number");
    expect(q("btn-preamp-dec")).not.toBeNull();
    expect(q("btn-preamp-inc")).not.toBeNull();
    expect(q("btn-auto-preamp")).not.toBeNull();
    // a régi kettőzés megszűnt: nincs külön kijelző-gomb és második Auto gomb
    expect(q("btn-eq-preamp-focus")).toBeNull();
    expect(q("btn-auto-preamp-header")).toBeNull();
  });

  it("a − és a + 0,5 dB-t lép, és a motorba megy (set_preamp)", () => {
    render(<EqHeaderControls />);
    click(q("btn-preamp-dec"));
    expect(lastPreamp()).toBe(-0.5);
    expect(useDspStore.getState().preamp).toBe(-0.5);
    click(q("btn-preamp-dec"));
    expect(lastPreamp()).toBe(-1);
    click(q("btn-preamp-inc"));
    expect(lastPreamp()).toBe(-0.5);
    expect(q<HTMLInputElement>("input-preamp")!.value).toBe("-0.5");
  });

  it("a teljes tartomány elérhető marad: a széleken a megfelelő gomb letilt, a mező −36…+12 dB", () => {
    useDspStore.setState({ preamp: -36, preampOrigin: "manual" });
    render(<EqHeaderControls />);
    expect(q<HTMLButtonElement>("btn-preamp-dec")!.disabled).toBe(true);
    expect(q<HTMLButtonElement>("btn-preamp-inc")!.disabled).toBe(false);
    const inp = q<HTMLInputElement>("input-preamp")!;
    expect(inp.min).toBe("-36");
    expect(inp.max).toBe("12");
    expect(inp.step).toBe("0.1");
  });

  it("a pontos érték beírható: Enterre megy ki, gépelés közben nem", () => {
    render(<EqHeaderControls />);
    const inp = q<HTMLInputElement>("input-preamp")!;
    act(() => {
      const setter = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")?.set;
      setter?.call(inp, "-4.3");
      inp.dispatchEvent(new InputEvent("input", { bubbles: true, inputType: "insertText", data: "3" }));
    });
    expect(sent.filter((m) => m.type === "set_preamp")).toEqual([]);
    act(() => {
      inp.dispatchEvent(new KeyboardEvent("keydown", { key: "Enter", bubbles: true }));
    });
    expect(lastPreamp()).toBe(-4.3);
  });

  it("az érték forrása szóval látszik, az értéket nem ismétli (ha nem marad szó, a teljes szöveg marad)", () => {
    expect(preampOriginWord("-3.0 dB (Kézi)")).toBe("Kézi");
    expect(preampOriginWord("Profil (-4.5 dB)")).toBe("Profil");
    expect(preampOriginWord("Auto (−6.5 dB)")).toBe("Auto");
    expect(preampOriginWord("0,0 dB (Tiszta)")).toBe("Tiszta");
    expect(preampOriginWord("0.0 dB (clean)")).toBe("clean");
    expect(preampOriginWord("-3.0 dB")).toBe("-3.0 dB");
    useDspStore.setState({ preamp: -3, preampOrigin: "manual" });
    render(<EqHeaderControls />);
    expect(q("preamp-origin")!.textContent).not.toMatch(/\d/);
    expect(q("preamp-origin")!.textContent!.trim().length).toBeGreaterThan(1);
  });

  it("egy nézetben egyszer szerepel: görbenézetben csak a fejlécben, vízesés vagy analóg mellett az EQ-panelben", () => {
    render(
      <>
        <EqHeaderControls />
        <EqInspectorPanel />
      </>
    );
    expect(all("input-preamp")).toHaveLength(1);
    expect(q("eq-header-controls")!.contains(q("input-preamp"))).toBe(true);
    expect(q("eq-inspector-panel")!.querySelector('[data-testid="preamp-control"]')).toBeNull();

    // a fejléc nincs a színpadon: a panel adja a vezérlőt, hogy a funkció ne vesszen el
    for (const mode of ["waterfall", "analog"] as const) {
      act(() => useDspStore.setState({ stageMode: mode }));
      render(<EqInspectorPanel />);
      expect(all("input-preamp")).toHaveLength(1);
      expect(all("btn-auto-preamp")).toHaveLength(1);
      expect(q("btn-preamp-dec")).not.toBeNull();
    }
  });
});

describe("G2: EQ-fejléc és DSP-lánc", () => {
  it("a grafikon eszközgombjai halkak (nincs kiemelt kitöltés), az állapotuk aria-pressed", () => {
    useDspStore.setState({ showEqCurve: true, showDelay: false, eqAutoFit: true });
    render(<EqHeaderControls />);
    const ids = [
      "btn-toggle-eq-curve",
      "btn-toggle-delay",
      "btn-toggle-phase",
      "btn-eq-fit-y",
      "btn-eq-autofit",
      "btn-eq-band-labels",
      "btn-eq-zoom-out",
      "btn-eq-zoom-in",
      "btn-eq-zoom-reset",
      "btn-eq-expand",
      "btn-eq-target",
    ];
    for (const id of ids) {
      const el = q(id);
      expect(el, id).not.toBeNull();
      expect(el!.className, id).toContain("aq-btn-ghost");
      expect(el!.className, id).not.toContain("aq-btn-primary");
    }
    expect(q("btn-toggle-eq-curve")!.getAttribute("aria-pressed")).toBe("true");
    expect(q("btn-toggle-delay")!.getAttribute("aria-pressed")).toBe("false");
    click(q("btn-toggle-delay"));
    expect(q("btn-toggle-delay")!.getAttribute("aria-pressed")).toBe("true");
    // a Reset gombon az ikon mellett felirat is van
    expect(q("btn-eq-zoom-reset")!.textContent!.trim().length).toBeGreaterThan(0);
  });

  it("G3b: egysoros fejléc; a ritkább vezérlők a két feliratos menüben vannak, zárva is a dokumentumban", async () => {
    await loadI18nAndRo();
    useAppStore.setState({ lang: "hu" });
    useDspStore.setState({ showEqCurve: true, showDelay: false, showPhase: false, eqZoomX: 1, eqExpanded: false, decramp: 0 });
    render(<EqHeaderControls />);
    const row = container.querySelector(".aq-eq-header-row1")!;
    expect(container.querySelector(".aq-eq-header-row2")).toBeNull();
    for (const id of ["btn-eq-header-toggle", "select-eq-mode", "preamp-control", "btn-eq-more-menu", "btn-eq-view-menu", "btn-eq-band-labels"]) {
      expect(row.contains(q(id)), id).toBe(true);
    }
    const more = document.querySelector('[data-testid="eq-more-menu"]')!;
    const view = document.querySelector('[data-testid="eq-view-menu"]')!;
    for (const id of ["select-decramp", "btn-eq-split"]) expect(more.contains(q(id)), id).toBe(true);
    for (const id of [
      "btn-toggle-eq-curve", "btn-toggle-delay", "btn-toggle-phase", "select-eq-db-range", "btn-eq-fit-y", "btn-eq-autofit",
      "select-eq-freq-range", "btn-eq-zoom-out", "slider-eq-zoom", "btn-eq-zoom-in", "btn-eq-zoom-reset", "btn-eq-target", "btn-eq-expand",
    ]) {
      expect(view.contains(q(id)), id).toBe(true);
    }
    // a menügomb kiírja az alaptól eltérő állást
    expect(q("btn-eq-view-menu")!.textContent).toBe("Nézet");
    expect(q("btn-eq-more-menu")!.textContent).toBe("További beállítások");
    click(q("btn-toggle-phase"));
    expect(q("btn-eq-view-menu")!.textContent).toBe("Nézet: Fázis");
    expect(q("btn-eq-view-menu")!.dataset.on).toBe("true");
    click(q("btn-eq-split"));
    expect(useDspStore.getState().eqSplit).toBe(true);
    expect(q("btn-eq-more-menu")!.textContent).toBe("További beállítások: Külön B / J");
    // külön bal / jobb szerkesztésnél a csatornaválasztó a sorban van
    expect(row.contains(q("btn-eq-ch-l"))).toBe(true);
    // a nagy nézet gombján felirat van
    expect(q("btn-eq-expand")!.textContent).toBe("Nagy nézet");
  });

  it("G3b: a kiválasztott sáv csúszkái (frekvencia logaritmikus, erősítés, Q) a számmezőkkel együtt állítanak", () => {
    useDspStore.setState({
      selectedModule: "eq",
      selectedBandIndex: 0,
      bands: [{ ...useDspStore.getState().bands[0]!, type: 1, freq: 1000, gain: 0, q: 1 }],
    });
    render(<EqInspectorPanel />);
    const set = (id: string, v: string) => {
      const el = q<HTMLInputElement>(id)!;
      expect(el, id).not.toBeNull();
      expect(el.type).toBe("range");
      act(() => {
        Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, v);
        el.dispatchEvent(new Event("input", { bubbles: true }));
      });
    };
    expect(Number(q<HTMLInputElement>("slider-band-freq")!.value)).toBeCloseTo(3, 3);
    set("slider-band-freq", "2");
    expect(useDspStore.getState().bands[0]!.freq).toBe(100);
    set("slider-band-gain", "-4.5");
    expect(useDspStore.getState().bands[0]!.gain).toBe(-4.5);
    set("slider-band-q", "0.301");
    expect(useDspStore.getState().bands[0]!.q).toBe(2);
    // a Preamp továbbra sem csúszka
    expect(container.querySelector('[data-testid="preamp-control"] input[type="range"]')).toBeNull();
  });
  it("a láncban minden modulnak van neve és feliratos kapcsolója; a bekapcsolt sor jelölt", () => {
    render(<DspChainInspector />);
    const rows = [...container.querySelectorAll<HTMLElement>("[data-dsp-row]")];
    expect(rows.length).toBeGreaterThanOrEqual(11);
    for (const row of rows) {
      const id = row.dataset.dspRow!;
      expect(row.querySelector(`#dsp-name-${id}`)!.textContent!.trim().length, id).toBeGreaterThan(0);
      const sw = row.querySelector('[role="switch"]')!;
      expect(sw.textContent!.trim().length, id).toBeGreaterThan(0);
      expect(row.dataset.on, id).toBe(sw.getAttribute("aria-checked"));
    }
    expect(container.querySelector<HTMLElement>('[data-dsp-row="eq"]')!.dataset.on).toBe("true");
    click(container.querySelector('[data-dsp-switch="limiter"]'));
    expect(container.querySelector<HTMLElement>('[data-dsp-row="limiter"]')!.dataset.on).toBe("true");
  });

  it("stíluslap: a beágyazott jelút-kártya semleges felületű, a levágó feliraté nem 1-es sormagasság", () => {
    const css = fs.readFileSync(path.resolve(__dirname, "../src/styles/app.css"), "utf8");
    const block = css.slice(css.indexOf("\n.aq-signal-embedded {"), css.indexOf(".aq-signal-steps {"));
    expect(block.length).toBeGreaterThan(100);
    expect(block).not.toContain("--hero-");
    const queue = fs.readFileSync(path.resolve(__dirname, "../src/components/QueuePanel.tsx"), "utf8");
    expect(queue).toMatch(/className="truncate leading-\[1\.35\]">\{pl\.name\}/);
  });
});
