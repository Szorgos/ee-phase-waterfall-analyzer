/**
 * Panelhelyek a Szobarajzon: a valódi komponens, a valódi tár és a valódi számítás. A rajz kerete 1036 × 500 px
 * (1 rajzegység = 1 px). A szoba kitalált, kerek méretű.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it } from "vitest";
import { panelPlan } from "@/dsp/firstReflections";
import { useAppStore } from "@/store/appStore";
import { panelViews } from "@/views/measure/roomPanelViews";
import { RoomPlanView } from "@/views/measure/RoomPlanView";
import {
  DEFAULT_ROOM_PANEL,
  DEFAULT_ROOM_PLAN,
  planLayout,
  readRoomPanel,
  ROOM_PANEL_STORAGE_KEY,
  useRoomPlanStore,
} from "@/views/measure/roomPlanStore";
import { click, loadI18nAndRo, q } from "./measureHarness";

let host: HTMLDivElement;
let root: Root;
const ctx = new Proxy({} as Record<string, unknown>, {
  get: (o, k) => (k in o ? o[k as string] : k === "measureText" ? () => ({ width: 40 }) : k === "createImageData" ? (w: number, h: number) => ({ data: new Uint8ClampedArray(4 * w * h) }) : () => undefined),
  set: (o, k, v) => ((o[k as string] = v), true),
});

/** Szokásos elrendezés egy 6 × 4 m-es szobában. */
const ROOM = { width: 6, depth: 4, height: 2.5 };
const spot = (x: number, y: number, z: number) => ({ dx: x - ROOM.width / 2, y, z });

beforeEach(() => {
  loadI18nAndRo();
  (globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;
  HTMLCanvasElement.prototype.getContext = (() => ctx) as unknown as HTMLCanvasElement["getContext"];
  Element.prototype.getBoundingClientRect = () =>
    ({ left: 0, top: 0, right: 1036, bottom: 500, width: 1036, height: 500, x: 0, y: 0 }) as DOMRect;
  localStorage.clear();
  useAppStore.setState({ lang: "hu" });
  useRoomPlanStore.setState({
    ...DEFAULT_ROOM_PLAN,
    room: ROOM,
    spots: { left: spot(2, 0.7, 1), right: spot(4, 0.7, 1), listener: spot(3, 3, 1) },
    dragging: false,
    map: "off",
    panels: false,
    panel: DEFAULT_ROOM_PANEL,
  });
  host = document.createElement("div");
  document.body.append(host);
  root = createRoot(host);
});
afterEach(() => {
  act(() => root.unmount());
  host.remove();
});

const render = () => act(() => root.render(<RoomPlanView />));
const text = (id: string) => q(id)?.textContent ?? "";
const layout = () => planLayout(useRoomPlanStore.getState());
const on = () => {
  render();
  click(q("room-panel-toggle"));
};
function pointer(id: string, kind: string, x: number, y: number) {
  const ev = new MouseEvent(kind, { bubbles: true, button: 0, clientX: x, clientY: y });
  Object.defineProperty(ev, "pointerId", { value: 1 });
  act(() => void q(id)!.dispatchEvent(ev));
}
const key = (id: string, k: string, shiftKey = false) =>
  act(() => void q(id)!.dispatchEvent(new KeyboardEvent("keydown", { key: k, shiftKey, bubbles: true })));
const corner = () =>
  act(() =>
    useRoomPlanStore.setState({ mirror: false, spots: { left: spot(5, 0.3, 1), right: spot(5.6, 0.9, 1), listener: spot(4.7, 1.2, 1.1) } })
  );

describe("Panelhelyek", () => {
  it("alapból ki van kapcsolva: a mai nézet minden kártyája és vezérlője megvan; be- és kikapcsolva is visszatér", () => {
    render();
    expect(q("room-panel-toggle")!.getAttribute("aria-checked")).toBe("false");
    const ids = () => [...host.querySelectorAll("[data-testid]")].map((e) => e.getAttribute("data-testid"));
    const before = ids();
    for (const id of ["room-plan-drawing", "room-plan-num-width", "room-plan-corners", "room-plan-symmetry", "room-plan-opening-add", "room-plan-calculated"]) {
      expect(before).toContain(id);
    }
    expect(q("room-panel-drawing")).toBeNull();
    click(q("room-panel-toggle"));
    expect(q("room-panel-toggle")!.getAttribute("aria-checked")).toBe("true");
    expect(q("room-plan-drawing")).toBeNull();
    expect(q("room-plan-num-width")).toBeNull();
    for (const id of ["room-panel-drawing", "room-panel-strip", "room-panel-side", "room-panel-list"]) expect(q(id), id).not.toBeNull();
    expect(text("room-panel-calculated")).toBe("Számított, nem mért");
    expect(text("room-panel-not-replace")).toBe("Tájékoztató számítás: nem helyettesíti a mérőmikrofonos mérést.");
    click(q("room-panel-toggle"));
    expect(ids()).toEqual(before);
  });

  it("a hullámtérképpel egyszerre csak az egyik lehet bekapcsolva; a kapcsoló nem mentődik", () => {
    render();
    click(q("room-plan-map-level"));
    click(q("room-panel-toggle"));
    expect(useRoomPlanStore.getState().map).toBe("off");
    key("room-plan-listener", "ArrowUp");
    expect(localStorage.getItem("aqulify_room_plan")).not.toContain("panels");
    click(q("room-plan-map-wave"));
    expect(useRoomPlanStore.getState()).toMatchObject({ map: "wave", panels: false });
    expect(q("room-plan-drawing")).not.toBeNull();
    expect(q("room-panel-drawing")).toBeNull();
  });

  it("a lista a számítás sorrendjét, helyét és szintjét írja ki; a padlónál nincs panelérték", () => {
    on();
    const { places } = panelPlan(layout(), []);
    expect(places.length).toBeGreaterThan(6);
    // képernyőolvasónak minden hely megvan, a szemnek öt és a „többi hely” sor
    expect(q("room-panel-list")!.querySelectorAll("li")).toHaveLength(places.length);
    expect(q("room-panel-list")!.querySelectorAll("li:not(.sr-only)")).toHaveLength(5);
    expect(text("room-panel-more")).toBe(`A többi hely (6–${places.length}.) a rajzon látszik.`);
    // padló, egyforma magasságból: félúton, (0,7 + 3) / 2 = 1,85 m; √6,29 az √(6,29 + 4)-hez: −2,1 dB
    expect(places[0]!.surface).toBe("floor");
    expect(text("room-panel-rank-1")).toContain("185 cm az elülső faltól");
    expect(text("room-panel-rank-1")).toContain("−2,1 dB");
    expect(text("room-panel-rank-1")).not.toContain("→");
    const ceiling = places.findIndex((p) => p.surface === "ceiling");
    expect(text(`room-panel-rank-${ceiling + 1}`)).toMatch(/^\d+Mennyezet · (bal|jobb) hangfal185 cm az elülső faltól(erős|közepes)−\d,\d → −\d\d dB/);
  });

  it("húzás közben minden azonnal követi, mentés csak elengedéskor; a jel ott marad a mutató alatt", () => {
    on();
    act(() => useRoomPlanStore.getState().setMirror(false));
    const { main, zoom } = panelViews(layout(), panelPlan(layout(), []));
    expect(zoom).toBeNull();
    const at = (x: number, y: number) => [main.ox + x * main.s, main.oy + y * main.s] as const;
    const list = text("room-panel-list");
    pointer("room-plan-listener", "pointerdown", ...at(3, 3));
    pointer("room-plan-listener", "pointermove", ...at(2.5, 2.4));
    expect(layout().listener).toEqual({ x: 2.5, y: 2.4, z: 1 });
    expect(text("room-panel-list")).not.toBe(list);
    expect(JSON.parse(localStorage.getItem("aqulify_room_plan")!).spots.listener.y).toBe(3);
    pointer("room-plan-listener", "pointerup", ...at(2.5, 2.4));
    expect(JSON.parse(localStorage.getItem("aqulify_room_plan")!).spots.listener.y).toBeCloseTo(2.4, 6);
    pointer("room-plan-listener", "pointermove", ...at(1, 1));
    expect(layout().listener.x).toBe(2.5);
  });

  it("billentyűvel a fotel és a hangfal is mozgatható (5 cm, Shifttel 1 cm), a tükrös mozgatás is él", () => {
    on();
    expect(q("room-plan-listener")!.getAttribute("aria-label")).toContain("Fotel");
    key("room-plan-listener", "ArrowUp");
    key("room-plan-listener", "ArrowRight", true);
    expect(layout().listener).toMatchObject({ x: 3.01, y: 2.95 });
    key("room-plan-left", "ArrowLeft");
    expect(layout().left.x).toBe(1.95);
    expect(layout().right.x).toBe(4.05);
  });

  it("sarokba ülő elrendezésnél nagyítás jelenik meg, és húzás közben a kerete nem mozdul", () => {
    on();
    expect(q("room-panel-zoom")).toBeNull();
    corner();
    const lens = () => q("room-panel-zoom")!.querySelector(".aq-rp-lens")!.getAttribute("x");
    const before = lens();
    pointer("room-plan-listener", "pointerdown", 400, 200);
    pointer("room-plan-listener", "pointermove", 340, 240);
    expect(lens()).toBe(before);
    pointer("room-plan-listener", "pointerup", 340, 240);
    expect(q("room-panel-zoom")?.querySelector(".aq-rp-lens")?.getAttribute("x")).not.toBe(before);
  });

  it("nyílásra nem kerül panel, és ezt a jelmagyarázat is kimondja", () => {
    on();
    expect(q("room-panel-front-left")).not.toBeNull();
    expect(text("room-panel-legend")).not.toContain("nyílásra");
    const x = panelPlan(layout(), []).reflections.find((r) => r.surface === "front" && r.speaker === "left")!.along;
    act(() => useRoomPlanStore.setState({ openings: [{ wall: "front", start: x - 0.2, width: 0.4, height: 2 }] }));
    expect(q("room-panel-front-left")).toBeNull();
    expect(q("room-panel-front-right")).not.toBeNull();
    expect(text("room-panel-legend")).toContain("nyílásra nem kerül panel");
  });

  it("anyag, vastagság, légrés: a görbe határa és a lista változik, a választás megmarad", () => {
    on();
    const good = () => Number(/(\d+) Hz/.exec(text("room-panel-good"))![1]);
    const start = good();
    click(q("room-panel-thickness-5"));
    expect(good()).toBeGreaterThan(start);
    const thin = good();
    click(q("room-panel-gap-10"));
    expect(good()).toBeLessThan(thin);
    click(q("room-panel-material-glasswool"));
    act(() => useRoomPlanStore.getState().movePlace("listener", { x: 3, y: 3.9, z: 1 }));
    expect(text("room-panel-good")).toContain("többnyire");
    expect(readRoomPanel()).toEqual({ material: "glasswool", thicknessCm: 5, gapCm: 10 });
    expect(q("room-panel-curve")!.getAttribute("aria-label")).toMatch(/^Számított elnyelés: 125 Hz-en \d+%/);
    localStorage.setItem(ROOM_PANEL_STORAGE_KEY, JSON.stringify({ material: "arany", thicknessCm: 15, gapCm: "5" }));
    expect(readRoomPanel()).toEqual({ ...DEFAULT_ROOM_PANEL, thicknessCm: 15 });
    localStorage.setItem(ROOM_PANEL_STORAGE_KEY, "{");
    expect(readRoomPanel()).toEqual(DEFAULT_ROOM_PANEL);
  });

  it("a 60 cm-es panel hullámhossz-határa ki van írva; nyers kulcs egyik nyelven sem látszik", () => {
    on();
    expect(text("room-panel-size-note")).toBe("Kb. 570 Hz alatt a 60 cm-es panel kisebb a hullámhossznál, ezért ott kevesebbet érhet.");
    expect(host.innerHTML).not.toContain("roomplan.");
    act(() => useAppStore.setState({ lang: "en" }));
    expect(host.textContent).toContain("Which could help the most?");
    expect(host.innerHTML).not.toContain("roomplan.");
  });

  it("túl közeli hallgatónál panelhely helyett az ok látszik, és a rajz tovább mozgatható", () => {
    on();
    act(() => useRoomPlanStore.getState().movePlace("listener", { x: 2.1, y: 0.9, z: 1 }));
    expect(text("room-panel-blocked")).toContain("túl közel van ehhez: Bal hangfal");
    expect(q("room-panel-list")).toBeNull();
    expect(host.querySelector(".aq-rp-panel")).toBeNull();
    key("room-plan-listener", "ArrowDown");
    expect(layout().listener.y).toBe(0.95);
  });

  it("szélső elrendezések és szobaméretek: a rajzban nincs NaN", () => {
    on();
    for (const room of [{ width: 1.5, depth: 1.5, height: 1.8 }, { width: 12, depth: 2, height: 5 }, { width: 2, depth: 12, height: 2.5 }]) {
      for (const y of [0, room.depth]) {
        act(() =>
          useRoomPlanStore.setState({
            room,
            spots: {
              left: { dx: -room.width / 2, y, z: 0 },
              right: { dx: room.width / 2, y, z: room.height },
              listener: { dx: 0, y: room.depth - y, z: 1 },
            },
          })
        );
        expect(host.innerHTML).not.toMatch(/NaN|Infinity|undefined/);
      }
    }
  });
});
