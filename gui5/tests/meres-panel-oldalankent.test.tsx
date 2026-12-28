/**
 * A Mérés oldalsó panelje oldalanként (A terv: az Eredmény és a Szobarajz képén nincs panel). A valódi kereten
 * (`InspektorShell`), a valódi Mérés nézeten és a valódi tárakon át ellenőrzi:
 * - széles ablakban az Eredmény és a Szobarajz oldalon a panel alapból csukva van, az Elemzés és a Lecsengés oldalon nyitva;
 * - a felső sáv panelgombja nyitja és csukja, a választás oldalanként megjegyződik (a tárolóban is);
 * - a csukott panel a DOM-ban marad, csak rejtve van; más nézet panelje nem változik; keskeny ablakban (fiók) nem hat;
 * - a „Részletek és alkalmazás” gomb a panelt a „Szobakorrekció (EQ)” résznél nyitja;
 * - a „Hallgasd meg” kártya „Korrekció alkalmazása” és „Visszavonás” gombja ugyanazt küldi és ugyanazt az állapotot
 *   mutatja, mint a panel gombjai.
 */
import fs from "node:fs";
import path from "node:path";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage, MeasurementResultMessage } from "@/ws/protocol";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const sent: ClientMessage[] = [];
vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: ClientMessage) => {
    sent.push(msg);
    return true;
  },
  sendEngineBinary: () => true,
  changeLanguageAndSync: () => {},
  changeTargetAndReconnect: () => {},
}));

import { useChartPrefs } from "@/components/chart/chartPrefs";
import { InspektorShell } from "@/shell/inspektor/Shell";
import type { ShellNavItem } from "@/shell/types";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useInspectorDockStore } from "@/store/inspectorDockStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { buildToolsViewSlots } from "@/views/ToolsView";
import {
  isPanelOpen,
  PANEL_DEFAULT_OPEN,
  readMeasurePrefs,
  useMeasureStore,
  type MeasurePage,
} from "@/views/measure/measureStore";
import { click, loadI18nAndRo, q, resetMeasure } from "./measureHarness";

const RESULT = JSON.parse(
  fs.readFileSync(path.resolve(__dirname, "fixtures/room-analysis", "noise_result.json"), "utf8")
) as MeasurementResultMessage;
const SHELL_CSS = fs.readFileSync(path.resolve(process.cwd(), "src/shell/inspektor/shell.css"), "utf8");

const NAV: readonly ShellNavItem[] = [
  { id: "sound", label: "Hangzás", shortcut: "Alt+1", icon: null },
  { id: "tools", label: "Eszközök", shortcut: "Alt+4", icon: null },
];

function setRoom(patch: Partial<ReturnType<typeof useToolsStore.getState>["room"]>) {
  useToolsStore.setState((prev) => ({ room: { ...prev.room, ...patch } }));
}

function mockMatchMedia(narrow: boolean) {
  window.matchMedia = vi.fn().mockImplementation((query: string) => ({
    matches: narrow && query.includes("max-width: 1179px"),
    media: query,
    addEventListener() {},
    removeEventListener() {},
    addListener() {},
    removeListener() {},
  })) as unknown as typeof window.matchMedia;
}

/** Egy másik nézet a saját paneljével (a keret szempontjából mindegy, melyik). */
const OTHER_SLOTS = {
  stage: <div data-testid="other-stage">Színpad</div>,
  inspector: <div data-testid="other-inspector">Panel</div>,
};

let container: HTMLDivElement;
let root: Root;
const origMatchMedia = window.matchMedia;

/** A valódi keret a valódi nézethelyekkel; a panel fiókjának állapota az alkalmazás tárából jön, mint az App-ban. */
function Frame({ view }: { view: "tools" | "sound" }) {
  const inspectorOpen = useAppStore((s) => s.inspectorOpen);
  return (
    <InspektorShell
      navItems={NAV}
      activeView={view}
      onSelectView={() => {}}
      slots={view === "tools" ? buildToolsViewSlots("measure") : OTHER_SLOTS}
      topRight={<div />}
      playerBar={<div />}
      inspectorOpen={inspectorOpen}
      onToggleInspector={useAppStore.getState().toggleInspector}
      onCloseInspector={() => useAppStore.getState().setInspectorOpen(false)}
      inspectorToggleLabel="Inspektor"
      mainNavAriaLabel="Fő navigáció"
      closeLabel="Bezárás"
    />
  );
}

const render = (view: "tools" | "sound" = "tools") => act(() => root.render(<Frame view={view} />));
const body = () => container.querySelector(".e2-body") as HTMLElement;
const hidden = () => body().getAttribute("data-inspector-hidden") === "true";
const toggle = () => q("btn-inspector-toggle") as HTMLButtonElement;
const page = (p: MeasurePage) => act(() => useMeasureStore.getState().setPage(p));
const applies = () => sent.filter((m) => m.type === "apply_measurement");

beforeAll(loadI18nAndRo);
beforeEach(() => {
  sent.length = 0;
  localStorage.clear();
  mockMatchMedia(false);
  useInspectorDockStore.getState().reloadFromStorage();
  useInspectorDockStore.getState().setPagePanel(null);
  useChartPrefs.setState({ hidden: {}, table: {}, zoom: {} });
  useAppStore.setState({
    lang: "hu",
    connectionPhase: "connected",
    activeView: "tools",
    toolsPage: "measure",
    inspectorOpen: false,
  });
  useSystemStore.setState({ activeModal: null });
  useDspStore.setState({ caps: ["library", "room_analysis", "room_phase", "room_resonances", "room_spectrogram"] });
  setRoom({
    result: { ...RESULT, channel: "left" },
    pointCount: 1,
    points: [{ id: 1, snr_db: 40, peak_db: -10, has_ir: true }],
    analysis: {},
    measureError: null,
    sweepRunning: false,
    pointsSyncing: false,
    applied: false,
  });
  resetMeasure("response");
  act(() => useMeasureStore.getState().setPage("result"));
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});
afterEach(() => {
  act(() => root.unmount());
  container.remove();
  window.matchMedia = origMatchMedia;
});

describe("Az oldalankénti állapot a Mérés tárában", () => {
  it("alap: Eredmény és Szobarajz csukva, Elemzés és Lecsengés nyitva", () => {
    expect(PANEL_DEFAULT_OPEN).toEqual({ result: false, analysis: true, decay: true, plan: false, subalign: false, archive: false });
    expect(useMeasureStore.getState().panelOpen).toEqual({});
    expect(isPanelOpen("result", {})).toBe(false);
    expect(isPanelOpen("plan", {})).toBe(false);
    expect(isPanelOpen("analysis", {})).toBe(true);
    expect(isPanelOpen("decay", {})).toBe(true);
  });

  it("a felhasználó választása oldalanként megjegyződik, és újratöltés után is megvan; a hibás tárolt érték nem számít", () => {
    act(() => useMeasureStore.getState().setPanelOpen("result", true));
    act(() => useMeasureStore.getState().setPanelOpen("decay", false));
    expect(readMeasurePrefs().panelOpen).toEqual({ result: true, decay: false });
    const stored = readMeasurePrefs().panelOpen;
    expect(isPanelOpen("plan", stored)).toBe(false);
    expect(isPanelOpen("analysis", stored)).toBe(true);

    const raw = JSON.parse(localStorage.getItem("aqulify_measure_view")!) as Record<string, unknown>;
    localStorage.setItem(
      "aqulify_measure_view",
      JSON.stringify({ ...raw, panelOpen: { result: "igen", plan: true, masik: true } })
    );
    expect(readMeasurePrefs().panelOpen).toEqual({ plan: true });
  });
});

describe("Széles ablak: a panel oldalanként csukható", () => {
  it("az Eredmény oldalon alapból rejtve van, de a DOM-ban marad; a felső sáv gombja nyitja és csukja", () => {
    render();
    expect(hidden()).toBe(true);
    // a panel tartalma megmarad (az állapota nem vész el), csak nem látszik
    expect(container.querySelector(".e2-inspector")).not.toBeNull();
    expect(q("meas-sec-eq")).not.toBeNull();
    expect(toggle().getAttribute("data-docked")).toBe("true");
    expect(toggle().getAttribute("aria-expanded")).toBe("false");

    click(toggle());
    expect(hidden()).toBe(false);
    expect(toggle().getAttribute("aria-expanded")).toBe("true");
    expect(useMeasureStore.getState().panelOpen.result).toBe(true);
    // a keret saját fiók-állapotához nem nyúl
    expect(useAppStore.getState().inspectorOpen).toBe(false);

    click(toggle());
    expect(hidden()).toBe(true);
    expect(readMeasurePrefs().panelOpen.result).toBe(false);
  });

  it("az Elemzés és a Lecsengés oldalon nyitva van, a Szobarajzon csukva; a választás oldalanként külön él", () => {
    render();
    page("analysis");
    expect(hidden()).toBe(false);
    expect(toggle().getAttribute("aria-expanded")).toBe("true");
    page("decay");
    expect(hidden()).toBe(false);
    page("plan");
    expect(hidden()).toBe(true);

    // a Szobarajzon kinyitja, az Elemzésen becsukja: a másik oldalak nem változnak
    click(toggle());
    expect(hidden()).toBe(false);
    page("analysis");
    click(toggle());
    expect(hidden()).toBe(true);
    page("result");
    expect(hidden()).toBe(true);
    page("decay");
    expect(hidden()).toBe(false);
    page("plan");
    expect(hidden()).toBe(false);
    page("analysis");
    expect(hidden()).toBe(true);
    expect(readMeasurePrefs().panelOpen).toEqual({ plan: true, analysis: false });
  });

  it("más nézet panelje nem változik: ott nincs rejtés és nincs széles ablakos panelgomb", () => {
    render();
    expect(useInspectorDockStore.getState().pagePanel).not.toBeNull();
    render("sound");
    // a Mérés elhagyásakor a kérés megszűnik
    expect(useInspectorDockStore.getState().pagePanel).toBeNull();
    expect(body().getAttribute("data-has-inspector")).toBe("true");
    expect(hidden()).toBe(false);
    expect(toggle().getAttribute("data-docked")).toBeNull();
  });

  it("a keret CSS-e: a rejtés csak dokkolt panelre szól, és a színpad egy oszlopot kap", () => {
    const rule = (sel: string) => {
      const at = SHELL_CSS.indexOf(sel);
      expect(at, sel).toBeGreaterThan(-1);
      return SHELL_CSS.slice(at, SHELL_CSS.indexOf("}", at));
    };
    expect(rule('.e2-shell[data-drawer="false"] .e2-body[data-inspector-hidden="true"] {')).toContain(
      "grid-template-columns: minmax(0, 1fr) !important"
    );
    expect(rule('.e2-body[data-inspector-hidden="true"] > .e2-inspector,')).toContain("display: none");
    expect(rule('.e2-inspector-mobile-btn[data-docked="true"] {')).toContain("display: inline-flex");
    // fiók-módra (data-drawer="true") nincs rejtő szabály
    expect(SHELL_CSS).not.toMatch(/data-drawer="true"\][^{]*data-inspector-hidden/);
  });
});

describe("Keskeny ablak (fiók): a régi működés marad", () => {
  it("nincs rejtés; a panelgomb a keret fiókját nyitja, az oldal tárolt állapota nem változik", () => {
    mockMatchMedia(true);
    useInspectorDockStore.getState().reloadFromStorage();
    render();
    expect(container.querySelector(".e2-shell")!.getAttribute("data-drawer")).toBe("true");
    expect(hidden()).toBe(false);
    expect(toggle().getAttribute("data-docked")).toBeNull();
    expect(toggle().getAttribute("aria-expanded")).toBe("false");

    click(toggle());
    expect(useAppStore.getState().inspectorOpen).toBe(true);
    expect(toggle().getAttribute("aria-expanded")).toBe("true");
    expect(useMeasureStore.getState().panelOpen).toEqual({});
  });
});

describe("„Részletek és alkalmazás”: a panel a Szobakorrekció résznél nyílik", () => {
  it("a csukott panelt kinyitja, a „Szobakorrekció (EQ)” részt lenyitja, és odagörget", async () => {
    const scrolled: Element[] = [];
    const orig = Element.prototype.scrollIntoView;
    Element.prototype.scrollIntoView = function (this: Element) {
      scrolled.push(this);
    };
    try {
      render();
      // előtte: a panel rejtve, a korrekció része csukva (a tartalma nincs kirajzolva)
      act(() => useMeasureStore.getState().setEqOpen(false));
      expect(hidden()).toBe(true);
      expect(q("meas-eq")).toBeNull();

      click(q("btn-res-details"));
      await act(async () => {
        await new Promise((r) => setTimeout(r, 60));
      });

      expect(hidden()).toBe(false);
      expect(useMeasureStore.getState().panelOpen.result).toBe(true);
      expect(q("meas-sec-eq-toggle")!.getAttribute("aria-expanded")).toBe("true");
      // a panelen ott vannak a korrekció vezérlői
      expect(q("meas-sec-eq")!.contains(q("meas-eq"))).toBe(true);
      expect(q("meas-sec-eq")!.contains(q("btn-room-apply"))).toBe(true);
      expect(scrolled).toContain(q("meas-sec-eq"));
    } finally {
      Element.prototype.scrollIntoView = orig;
    }
  });
});

describe("„Hallgasd meg” kártya: alkalmazás és visszavonás a panellel közös forrásból", () => {
  const cardApply = () => q("btn-res-apply") as HTMLButtonElement;
  const cardUndo = () => q("btn-res-undo") as HTMLButtonElement;
  const panelApply = () => q("btn-room-apply") as HTMLButtonElement;
  const panelUndo = () => q("btn-room-undo") as HTMLButtonElement;

  it("a két gomb a „Hallgasd meg” kártyán van, csukott panel mellett is; a panelen is megmaradt", () => {
    render();
    act(() => useMeasureStore.getState().setEqOpen(true));
    expect(hidden()).toBe(true);
    expect(q("res-listen")!.contains(cardApply())).toBe(true);
    expect(q("res-listen")!.contains(cardUndo())).toBe(true);
    expect(panelApply()).not.toBeNull();
    expect(panelUndo()).not.toBeNull();
    // ugyanaz a felirat és ugyanaz az állapot
    expect(cardApply().textContent).toBe(panelApply().textContent);
    expect(cardUndo().textContent).toBe(panelUndo().textContent);
    expect(cardApply().disabled).toBe(panelApply().disabled);
    expect(cardApply().disabled).toBe(false);
    expect(cardUndo().getAttribute("aria-disabled")).toBe("true");
    expect(panelUndo().getAttribute("aria-disabled")).toBe("true");
  });

  it("egyszerre egy kiemelt gomb látszik: csukott panelnél a kártyáé, nyitottnál a panelé", () => {
    render();
    act(() => useMeasureStore.getState().setEqOpen(true));
    expect(hidden()).toBe(true);
    expect(panelApply().classList.contains("aq-btn-primary")).toBe(true);
    expect(cardApply().classList.contains("aq-btn-primary")).toBe(true);
    click(toggle());
    expect(hidden()).toBe(false);
    expect(panelApply().classList.contains("aq-btn-primary")).toBe(true);
    expect(cardApply().classList.contains("aq-btn-primary")).toBe(false);
  });

  it("a kártya gombja ugyanazt az üzenetet küldi a motornak, mint a panelé, és a visszavonás is közös", () => {
    render();
    act(() => useMeasureStore.getState().setEqOpen(true));

    click(panelApply());
    expect(applies()).toHaveLength(1);
    const fromPanel = applies()[0];
    expect(useToolsStore.getState().room.applied).toBe(true);
    // az alkalmazott állapot mindkét helyen látszik: a visszavonás élő
    expect(cardUndo().getAttribute("aria-disabled")).toBeNull();
    expect(panelUndo().getAttribute("aria-disabled")).toBeNull();

    click(cardUndo());
    expect(useToolsStore.getState().room.applied).toBe(false);
    expect(cardUndo().getAttribute("aria-disabled")).toBe("true");
    expect(panelUndo().getAttribute("aria-disabled")).toBe("true");

    sent.length = 0;
    click(cardApply());
    expect(applies()).toHaveLength(1);
    expect(applies()[0]).toEqual(fromPanel);
    expect(useToolsStore.getState().room.applied).toBe(true);
    expect(panelUndo().getAttribute("aria-disabled")).toBeNull();

    click(panelUndo());
    expect(useToolsStore.getState().room.applied).toBe(false);
    expect(cardUndo().getAttribute("aria-disabled")).toBe("true");
  });

  it("mérés nélkül nincs gombsor a kártyán (nincs mit alkalmazni)", () => {
    setRoom({ result: null });
    render();
    expect(q("btn-res-apply")).toBeNull();
    expect(q("btn-res-undo")).toBeNull();
  });
});
