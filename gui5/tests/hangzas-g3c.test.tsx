import { act, type ReactNode } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";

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
import { EQ_BAND_PALETTE, useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { useTargetOverlayStore } from "@/store/targetOverlayStore";
import { EqBandTable } from "@/views/sound/EqBandTable";
import { EqHeaderControls } from "@/views/sound/EqHeaderControls";
import { ProfileToolbar } from "@/views/sound/ProfileToolbar";
import { SoundStatusRow } from "@/views/sound/SoundStatusRow";
import { loadI18nAndRo } from "./measureHarness";

/**
 * G3c (asztali újradizájn, Hangzás nézet): szerkeszthető sávtáblázat (bal és jobb egymás mellett), állapotsor,
 * egyetlen „Feldolgozott / Eredeti” kapcsoló, és az „Összekapcsolás” gomb nem látszik lenyomottnak.
 */

let container: HTMLDivElement;
let root: Root;

const render = (node: ReactNode) => act(() => root.render(node));
const q = <T extends HTMLElement = HTMLElement>(id: string) =>
  container.querySelector<T>(`[data-testid="${id}"]`) ?? document.querySelector<T>(`[data-testid="${id}"]`);
const band = (freq: number, gain: number, q = 1, type = 1) => ({ type, freq, gain, q, mode: 0, slope: 0 }) as never;
const type_ = (el: HTMLInputElement, v: string) => {
  act(() => {
    el.focus();
    Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, v);
    el.dispatchEvent(new Event("input", { bubbles: true }));
  });
};

beforeAll(() => loadI18nAndRo());

beforeEach(() => {
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
  sent.splice(0);
  localStorage.clear();
  useAppStore.setState({ connectionPhase: "connected", lang: "hu" });
  useDspStore.setState({
    hasEngineState: true,
    bands: [band(60, 3), band(120, -4, 2), band(900, 1.5)],
    bandsR: [],
    eqSplit: false,
    eqActiveChannel: "L",
    selectedBandIndex: 0,
    editZone: 0,
    preamp: 0,
    preampOrigin: "clean",
    stageMode: "curve",
    selectedModule: "eq",
    ir: null,
    ab: { ...useDspStore.getState().ab, eq: false, conv: false },
    modules: { ...useDspStore.getState().modules, eq: true, convolver: false, limiter: false },
  });
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
});

describe("G3c: sávtáblázat", () => {
  it("összekapcsolt oldalaknál egy táblázat van; a mező átírása a sávot állítja és kiválasztja", () => {
    render(<EqBandTable />);
    expect(q("eq-band-table-l")).not.toBeNull();
    expect(q("eq-band-table-r")).toBeNull();
    expect(q("eq-band-table-state")!.textContent).toBe("A két oldal össze van kapcsolva");
    expect(q<HTMLInputElement>("tbl-l-1-freq")!.value).toBe("120");
    expect(q<HTMLInputElement>("tbl-l-1-gain")!.value).toBe("-4.0");

    type_(q<HTMLInputElement>("tbl-l-1-gain")!, "-6.5");
    const st = useDspStore.getState();
    expect(st.bands[1]!.gain).toBe(-6.5);
    expect(st.bands[0]!.gain).toBe(3);
    expect(st.selectedBandIndex).toBe(1);
    expect(q("eq-band-table-l")!.querySelector('[data-band-row="1"]')!.getAttribute("data-current")).toBe("true");

    type_(q<HTMLInputElement>("tbl-l-2-freq")!, "1000");
    expect(useDspStore.getState().bands[2]!.freq).toBe(1000);
    type_(q<HTMLInputElement>("tbl-l-0-q")!, "4");
    expect(useDspStore.getState().bands[0]!.q).toBe(4);
  });

  it("külön bal / jobb szerkesztésnél a két oldal egymás mellett áll, és mindegyik a saját oldalát állítja", () => {
    useDspStore.setState({ eqSplit: true, bandsR: [band(70, 2), band(130, -5, 2)] });
    render(<EqBandTable />);
    expect(q("eq-band-table-state")!.textContent).toBe("A két oldal külön van szerkesztve");
    expect(q("eq-band-table-l")!.textContent).toContain("Bal");
    expect(q("eq-band-table-r")!.textContent).toContain("Jobb");

    type_(q<HTMLInputElement>("tbl-r-1-gain")!, "-7");
    let st = useDspStore.getState();
    expect(st.bandsR[1]!.gain).toBe(-7);
    expect(st.bands[1]!.gain).toBe(-4);
    expect(st.eqActiveChannel).toBe("R");
    expect(st.selectedBandIndex).toBe(1);

    type_(q<HTMLInputElement>("tbl-l-0-freq")!, "55");
    st = useDspStore.getState();
    expect(st.bands[0]!.freq).toBe(55);
    expect(st.bandsR[0]!.freq).toBe(70);
    expect(st.eqActiveChannel).toBe("L");
  });

  it("a típus a táblázatból is választható", () => {
    render(<EqBandTable />);
    const sel = q<HTMLSelectElement>("tbl-l-0-type")!;
    act(() => {
      Object.getOwnPropertyDescriptor(HTMLSelectElement.prototype, "value")!.set!.call(sel, "2");
      sel.dispatchEvent(new Event("change", { bubbles: true }));
    });
    expect(useDspStore.getState().bands[0]!.type).toBe(2);
  });

  it("Enter ugyanabban az oszlopban a következő sorra lép", async () => {
    vi.useFakeTimers();
    try {
      render(<EqBandTable />);
      const first = q<HTMLInputElement>("tbl-l-0-gain")!;
      act(() => first.focus());
      act(() => {
        first.dispatchEvent(new KeyboardEvent("keydown", { key: "Enter", bubbles: true }));
      });
      act(() => vi.runAllTimers());
      expect(document.activeElement).toBe(q("tbl-l-1-gain"));
    } finally {
      vi.useRealTimers();
    }
  });

  it("kikapcsolt Equalizernél figyelmeztető sor látszik, a táblázat halvány, és a gomb bekapcsolja", () => {
    useDspStore.setState({ modules: { ...useDspStore.getState().modules, eq: false } });
    render(<EqBandTable />);
    expect(q("eq-band-table-off")!.textContent).toContain("ki van kapcsolva");
    expect(container.querySelector(".aq-eq-table-body")!.getAttribute("data-dim")).toBe("true");
    act(() => q("btn-eq-band-table-on")!.click());
    expect(useDspStore.getState().modules.eq).toBe(true);
    expect(sent.some((m) => m.type === "set_module_eq" && m.val === 1)).toBe(true);
  });

  it("a sorszám a grafikon pöttyének színét kapja, a szám megmarad", () => {
    render(<EqBandTable />);
    const chip = q("tbl-l-1-num")!;
    expect(chip.textContent).toBe("2");
    const probe = document.createElement("span");
    probe.style.backgroundColor = EQ_BAND_PALETTE[1];
    expect(chip.style.backgroundColor).toBe(probe.style.backgroundColor);
    expect(q("tbl-l-0-num")!.style.backgroundColor).not.toBe(chip.style.backgroundColor);
  });

  it("sortörlés a táblázatból: a sor sávja törlődik, és visszavonható", () => {
    render(<EqBandTable />);
    act(() => q("tbl-l-1-del")!.click());
    expect(useDspStore.getState().bands.map((b) => b.freq)).toEqual([60, 900]);
    expect(sent.some((m) => m.type === "set_eq")).toBe(true);
    const toast = useSystemStore.getState().toasts.at(-1)!;
    expect(toast.action).toBeTruthy();
    act(() => toast.action!.onClick());
    expect(useDspStore.getState().bands.map((b) => b.freq)).toEqual([60, 120, 900]);
  });

  it("új sáv a táblázatból: külön szerkesztésnél arra az oldalra kerül, amelyiknek a gombját megnyomták", () => {
    useDspStore.setState({ eqSplit: true, bandsR: [band(70, 2)] });
    render(<EqBandTable />);
    act(() => q("btn-tbl-r-add")!.click());
    let st = useDspStore.getState();
    expect(st.bandsR.length).toBe(2);
    expect(st.bands.length).toBe(3);
    expect(st.eqActiveChannel).toBe("R");
    act(() => q("btn-tbl-l-add")!.click());
    st = useDspStore.getState();
    expect(st.bands.length).toBe(4);
    expect(st.bandsR.length).toBe(2);
  });

  it("a táblázat elrejthető, és az állás megmarad", () => {
    render(<EqBandTable />);
    act(() => q("btn-eq-band-table")!.click());
    expect(q("eq-band-table-l")).toBeNull();
    expect(q("btn-eq-band-table")!.getAttribute("aria-expanded")).toBe("false");
    act(() => root.unmount());
    root = createRoot(container);
    render(<EqBandTable />);
    expect(q("eq-band-table-l")).toBeNull();
  });
});

describe("G3c: állapotsor", () => {
  it("kiírja, mi szól most és melyik profil az aktív", () => {
    useDspStore.setState({ presetsDoc: { ...useDspStore.getState().presetsDoc, active: "Nappali" } });
    render(<SoundStatusRow />);
    expect(q("sound-status-eq")!.textContent).toMatch(/^Equalizer · .+ · 3 sáv$/);
    expect(q("sound-status-conv")).toBeNull();
    expect(q("sound-status-profile")!.textContent).toContain("Nappali");
    expect(q("sound-status-now")!.getAttribute("data-live")).toBe("true");
  });

  it("Convolver mellett, kikapcsolt Equalizerrel külön kiírja, hogy az EQ sávjai nem szólnak", () => {
    useDspStore.setState({
      modules: { ...useDspStore.getState().modules, eq: false, convolver: true },
      ir: { name: "szoba.wav", sr: 48000, channels: 2, frames: 65536 },
    });
    render(<SoundStatusRow />);
    expect(q("sound-status-eq")).toBeNull();
    expect(q("sound-status-conv")!.textContent).toBe("Convolver · szoba.wav");
    expect(q("sound-status-eq-off")!.textContent).toContain("nem szólnak");
  });

  it("a célgörbe neve és fajtája is olvasható; cél nélkül a cella nincs ott", () => {
    useTargetOverlayStore.getState().clearTargets();
    render(<SoundStatusRow />);
    expect(q("sound-status-target")).toBeNull();
    act(() => useTargetOverlayStore.getState().setSlotTarget(0, "builtin:room_warm"));
    expect(q("sound-status-target")!.getAttribute("data-kind")).toBe("room");
    expect(q("sound-status-target")!.textContent).toContain("szobai cél");
    expect(q("sound-status-target")!.textContent).toContain("a hangot nem alakítja");
    act(() => useTargetOverlayStore.getState().clearTargets());
    expect(q("sound-status-target")).toBeNull();
  });

  it("ha semmi nincs bekapcsolva, azt írja ki, és nincs kiemelés", () => {
    useDspStore.setState({ modules: { ...useDspStore.getState().modules, eq: false, convolver: false }, bands: [] });
    render(<SoundStatusRow />);
    expect(q("sound-status-none")).not.toBeNull();
    expect(q("sound-status-now")!.getAttribute("data-live")).toBeNull();
    expect(q("sound-status-eq-off")).toBeNull();
  });
});

describe("G3c: egyetlen „Feldolgozott / Eredeti” kapcsoló", () => {
  it("K1: az állapotsor nem az eszközsor része (a görbe kártyájának alsó sora lett)", () => {
    render(<ProfileToolbar />);
    expect(q("sound-status-now")).toBeNull();
    expect(q("ab-scope-note")).toBeNull();
    // P1 (2026-12-24): ha a színpadon az EQ-fejléc látszik, a váltó annak a sorában van, nem az eszközsorban
    expect(q("btn-eq-ab-original")).toBeNull();
    render(<EqHeaderControls />);
    expect(q("btn-eq-ab-original")).not.toBeNull();
    expect(q("sound-status-now")).toBeNull();
  });

  it("csak Convolver mellett a Convolverre hat (set_conv_compare), és nem szürke", () => {
    useDspStore.setState({ modules: { ...useDspStore.getState().modules, eq: false, convolver: true } });
    // K1: az állapotsor (benne a „mire hat” megjegyzés) a görbe kártyájának alsó sora, nem az eszközsor része
    render(
      <>
        <EqHeaderControls />
        <SoundStatusRow />
      </>
    );
    const orig = q<HTMLButtonElement>("btn-eq-ab-original")!;
    expect(orig.getAttribute("aria-disabled")).toBeNull();
    act(() => orig.click());
    expect(sent.filter((m) => m.type.endsWith("_compare"))).toEqual([{ type: "set_conv_compare", compare: 1 }]);
    expect(q("ab-scope-note")!.textContent).toContain("Convolver");
  });

  it("Equalizer és Convolver együtt: mindkettőre hat; ha egyik sem szól, le van tiltva", () => {
    useDspStore.setState({ modules: { ...useDspStore.getState().modules, eq: true, convolver: true } });
    render(<EqHeaderControls />);
    act(() => q("btn-eq-ab-original")!.click());
    expect(sent.filter((m) => m.type.endsWith("_compare")).map((m) => m.type).sort()).toEqual([
      "set_conv_compare",
      "set_eq_compare",
    ]);
    act(() => useDspStore.setState({ modules: { ...useDspStore.getState().modules, eq: false, convolver: false } }));
    expect(q<HTMLButtonElement>("btn-eq-ab-original")!.getAttribute("aria-disabled")).toBe("true");
    expect(q("ab-scope-note")).toBeNull();
  });
});

describe("G3c: „Összekapcsolás” gomb", () => {
  it("külön szerkesztésnél a művelet neve áll rajta, lenyomott állás nélkül; mellette a tényleges állapot", () => {
    useDspStore.setState({ eqSplit: true, bandsR: [band(70, 2)] });
    render(<EqHeaderControls />);
    const btn = q("btn-eq-split")!;
    expect(btn.textContent).toBe("Összekapcsolás…");
    expect(btn.hasAttribute("aria-pressed")).toBe(false);
    expect(btn.className).not.toContain("aq-btn-ghost");
    expect(btn.closest(".aq-eq-menu-row")!.textContent).toContain("A két oldal külön van szerkesztve");
  });
});
