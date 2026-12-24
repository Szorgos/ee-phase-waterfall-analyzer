/**
 * Szobarajz-nézet (mérőterv, 7b): a valódi komponens, a valódi tár és a valódi számítás. A jsdom nem rajzol, ezért a
 * vászon mindent elnyelő környezetet kap, és a rajz kerete 560 × 384 px (1 rajzegység = 1 px).
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import * as roomOpening from "@/dsp/roomOpening";
import { useAppStore } from "@/store/appStore";
import { alignMeasured, DRAFT_DRAG_VOLUME, RoomPlanView, type RoomPlanViewProps } from "@/views/measure/RoomPlanView";
import {
  CORNER_DISTANCE,
  DEFAULT_ROOM_PLAN,
  planLayout,
  planOpenings,
  readRoomPlan,
  ROOM_PLAN_STORAGE_KEY,
  useRoomPlanStore,
} from "@/views/measure/roomPlanStore";
import { click, loadI18nAndRo, q } from "./measureHarness";

const compute = vi.spyOn(roomOpening, "computeRoomCurves");

let host: HTMLDivElement;
let root: Root;

const ctx = new Proxy({} as Record<string, unknown>, {
  get: (o, k) => (k in o ? o[k as string] : k === "measureText" ? () => ({ width: 40 }) : () => undefined),
  set: (o, k, v) => ((o[k as string] = v), true),
});

beforeEach(() => {
  loadI18nAndRo();
  (globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;
  HTMLCanvasElement.prototype.getContext = (() => ctx) as unknown as HTMLCanvasElement["getContext"];
  Element.prototype.getBoundingClientRect = () =>
    ({ left: 0, top: 0, right: 560, bottom: 384, width: 560, height: 384, x: 0, y: 0 }) as DOMRect;
  localStorage.clear();
  useAppStore.setState({ lang: "hu" });
  useRoomPlanStore.setState({ ...DEFAULT_ROOM_PLAN, dragging: false });
  compute.mockClear();
  host = document.createElement("div");
  document.body.append(host);
  root = createRoot(host);
});
afterEach(() => {
  act(() => root.unmount());
  host.remove();
});

const render = (props: RoomPlanViewProps = {}) => act(() => root.render(<RoomPlanView {...props} />));
const text = (id: string) => q(id)?.textContent ?? "";
const layout = () => planLayout(useRoomPlanStore.getState());

function type(id: string, value: string) {
  const el = q(id) as HTMLInputElement;
  act(() => {
    Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, value);
    el.dispatchEvent(new Event("input", { bubbles: true }));
  });
}
function pointer(id: string, kind: string, x: number, y: number) {
  const ev = new MouseEvent(kind, { bubbles: true, button: 0, clientX: x, clientY: y });
  Object.defineProperty(ev, "pointerId", { value: 1 });
  act(() => {
    q(id)!.dispatchEvent(ev);
  });
}
const key = (id: string, k: string, shiftKey = false) =>
  act(() => {
    q(id)!.dispatchEvent(new KeyboardEvent("keydown", { key: k, shiftKey, bubbles: true }));
  });
const saved = () => JSON.parse(localStorage.getItem(ROOM_PLAN_STORAGE_KEY) ?? "null");

describe("Szobarajz-nézet", () => {
  it("a görbe fölött mindig ott a „Számított, nem mért”, akkor is, ha a görbe nem számolható", () => {
    render();
    expect(text("room-plan-calculated")).toBe("Számított, nem mért");
    expect(q("room-plan-chart")).not.toBeNull();
    type("room-plan-listener-y", "0.8");
    type("room-plan-listener-x", "1.2");
    expect(q("room-plan-chart")).toBeNull();
    expect(host.textContent).toContain("túl közel van ehhez: Bal hangfal. Legalább 0,5 m");
    expect(text("room-plan-calculated")).toBe("Számított, nem mért");
  });

  it("magyarul és angolul minden felirat megvan (nyers kulcs nem látszik)", () => {
    render();
    expect(host.textContent).toContain("Szimmetrikus");
    expect(host.innerHTML).not.toContain("roomplan.");
    act(() => useAppStore.setState({ lang: "en" }));
    expect(text("room-plan-calculated")).toBe("Calculated, not measured");
    expect(host.textContent).toContain("Symmetrical");
    expect(host.innerHTML).not.toContain("roomplan.");
  });

  it("a hallgató húzható; mentés csak elengedéskor van, és a szimmetria felirata követi", () => {
    render();
    // 4 × 5 m-es szoba: 60,8 px/m
    const s = 304 / 5;
    pointer("room-plan-listener", "pointerdown", 280, 200);
    pointer("room-plan-listener", "pointermove", 280 - 0.5 * s, 200 + 0.4 * s);
    expect(layout().listener).toEqual({ x: 1.5, y: 3.6, z: 1.1 });
    expect(saved()).toBeNull();
    pointer("room-plan-listener", "pointerup", 0, 0);
    expect(saved().spots.listener.y).toBeCloseTo(3.6, 6);
    expect(text("room-plan-symmetry")).toBe("Nem szimmetrikusA hallgató 50 cm-rel balra van a középvonaltól.");
    pointer("room-plan-listener", "pointermove", 400, 300);
    expect(layout().listener.x).toBe(1.5);
  });

  it("a falon túlra húzott hangfal a falnál áll meg, a párja tükrösen követi; külön mozgatva nem", () => {
    render();
    pointer("room-plan-left", "pointerdown", 200, 100);
    pointer("room-plan-left", "pointermove", -900, -900);
    pointer("room-plan-left", "pointerup", 0, 0);
    expect(layout().left).toEqual({ x: 0, y: 0, z: 0.9 });
    expect(layout().right).toEqual({ x: 4, y: 0, z: 0.9 });
    click(q("room-plan-mirror"));
    key("room-plan-right", "ArrowLeft");
    key("room-plan-right", "ArrowDown", true);
    expect(layout().right).toEqual({ x: 3.95, y: 0.01, z: 0.9 });
    expect(layout().left).toEqual({ x: 0, y: 0, z: 0.9 });
    expect(text("room-plan-symmetry")).toContain("A jobb hangfal 5 cm-rel távolabb áll a saját oldalfalától");
  });

  it("a méret gépelése közben átmenetileg kicsi szoba nem tolja el véglegesen a hangfalakat", () => {
    render();
    type("room-plan-num-width", "1.5");
    expect(layout().left.x).toBe(0);
    type("room-plan-num-width", "6");
    expect(layout().left.x).toBe(2);
    expect(layout().right.x).toBe(4);
    expect(text("room-plan-symmetry")).toContain("Szimmetrikus");
  });

  it("tartományon kívüli méret nem jut a számításba", () => {
    render();
    type("room-plan-num-depth", "40");
    expect(useRoomPlanStore.getState().room.depth).toBe(5);
    expect((q("room-plan-num-depth") as HTMLInputElement).getAttribute("aria-invalid")).toBe("true");
  });

  it("nagy szobánál húzás közben közelítő görbe, elengedéskor teljes; kis szobánál mindig teljes", () => {
    const lastDraft = () => compute.mock.calls.at(-1)![3];
    render();
    pointer("room-plan-listener", "pointerdown", 280, 200);
    pointer("room-plan-listener", "pointermove", 285, 200);
    expect(lastDraft()).toBe(false);
    pointer("room-plan-listener", "pointerup", 285, 200);

    act(() => useRoomPlanStore.setState({ room: { width: 8, depth: 9, height: 3 } }));
    expect(8 * 9 * 3).toBeGreaterThan(DRAFT_DRAG_VOLUME);
    pointer("room-plan-listener", "pointerdown", 280, 200);
    pointer("room-plan-listener", "pointermove", 290, 200);
    expect(lastDraft()).toBe(true);
    pointer("room-plan-listener", "pointerup", 290, 200);
    expect(lastDraft()).toBe(false);
  });

  it("a mért görbe csak a saját hangfalánál látszik, felirattal", () => {
    const freqs = [10, 40, 100, 200, 1000];
    render({ measured: { left: { label: "1. pont", freqs, db: [0, 1, 2, 3, 4] } } });
    expect(host.textContent).not.toContain("1. pont");
    click(q("room-plan-ch-left"));
    expect(host.textContent).toContain("1. pont (mért, a számított szintjéhez igazítva)");
    expect(saved().channel).toBe("left");
  });
});

describe("nyílás és sarok", () => {
  const openings = () => planOpenings(useRoomPlanStore.getState());
  const wall = (id: string) => q(`room-plan-wall-${id}`)!.getAttribute("d")!;
  /** A háttérszámítás (jsdom-ban Worker nélkül, a fő szálon) megvárása. */
  const settle = async () => {
    const n = compute.mock.calls.length;
    await act(async () => {
      await vi.waitFor(() => expect(compute.mock.calls.length).toBeGreaterThan(n), { timeout: 20000 });
      await new Promise((r) => setTimeout(r, 0));
    });
  };

  it("alapból nincs nyílás; hozzáadva a jobb fal megszakad, felirattal és az őszinte magyarázattal", async () => {
    render();
    expect(q("room-plan-opening-0")).toBeNull();
    expect(wall("right").match(/M/g)).toHaveLength(1);
    click(q("room-plan-opening-add"));
    await settle();
    expect(openings()).toEqual([{ wall: "right", start: 1.5, width: 2, height: 2.6 }]);
    expect(wall("right").match(/M/g)).toHaveLength(2);
    expect(wall("left").match(/M/g)).toHaveLength(1);
    expect(q("room-plan-opening-0")!.querySelector("text")!.textContent).toBe("Nyílás");
    expect(text("room-plan-opening-note")).toBe(
      "A nyílást úgy számoljuk, mintha ott a hang kimenne, és nem jönne vissza. A szomszéd helyiség a legmélyebb hangokból visszaadhat valamennyit."
    );
    expect(text("room-plan-symmetry")).toBe(
      "Nem szimmetrikusA jobb falon 2,0 m-es nyílás van: a két hangfal mélyhangja eltérhet."
    );
    expect(q("room-plan-chart")).not.toBeNull();
    expect(saved().openings).toHaveLength(1);
  }, 60000);

  it("a nyílás a falon tolható, a két végénél átméretezhető, egérrel és nyíllal; a falon túl nem megy", () => {
    render();
    click(q("room-plan-opening-add"));
    const s = 304 / 5;
    pointer("room-plan-opening-0-move", "pointerdown", 400, 200);
    pointer("room-plan-opening-0-move", "pointermove", 380, 200 + 0.5 * s);
    expect(openings()[0]).toMatchObject({ start: 2, width: 2 });
    pointer("room-plan-opening-0-move", "pointermove", 400, 2000);
    pointer("room-plan-opening-0-move", "pointerup", 400, 2000);
    expect(openings()[0]).toMatchObject({ start: 3, width: 2 });
    pointer("room-plan-opening-0-start", "pointerdown", 400, 200);
    pointer("room-plan-opening-0-start", "pointermove", 400, 200 - s);
    pointer("room-plan-opening-0-start", "pointerup", 400, 200 - s);
    expect(openings()[0]).toMatchObject({ start: 2, width: 3 });
    key("room-plan-opening-0-end", "ArrowUp");
    expect(openings()[0]).toMatchObject({ start: 2, width: 2.95 });
    key("room-plan-opening-0-move", "ArrowUp", true);
    expect(openings()[0]).toMatchObject({ start: 1.99, width: 2.95 });
    key("room-plan-opening-0-move", "ArrowLeft");
    expect(openings()[0]).toMatchObject({ start: 1.99, width: 2.95 });
  });

  it("számmezővel és falválasztóval is állítható; a másodiknál sorszám, átfedésnél szöveges ok, több nem adható", () => {
    render();
    click(q("room-plan-opening-add"));
    type("room-plan-opening-0-width", "1.2");
    type("room-plan-opening-0-height", "2.1");
    expect(openings()[0]).toMatchObject({ width: 1.2, height: 2.1 });
    click(q("room-plan-opening-add"));
    expect((q("room-plan-opening-add") as HTMLButtonElement).disabled).toBe(true);
    expect(q("room-plan-opening-1")!.querySelector("text")!.textContent).toBe("2. nyílás");
    act(() => {
      const el = q("room-plan-opening-1-wall") as HTMLSelectElement;
      el.value = "right";
      el.dispatchEvent(new Event("change", { bubbles: true }));
    });
    expect(host.textContent).toContain("A két nyílás átfedi egymást ugyanazon a falon.");
    click(q("room-plan-opening-1-remove"));
    click(q("room-plan-opening-0-remove"));
    expect(openings()).toEqual([]);
    expect(text("room-plan-symmetry")).toContain("Szimmetrikus");
  });

  it("a teljes magasságú nyílás a szoba magasságát követi, és a szoba átmeneti kicsinyítése nem rontja el", () => {
    const st = useRoomPlanStore.getState();
    st.addOpening();
    st.setSize("height", 3);
    expect(openings()[0]!.height).toBe(3);
    st.setSize("depth", 1.5);
    expect(openings()[0]).toMatchObject({ start: 0, width: 1.5 });
    st.setSize("depth", 5);
    expect(openings()[0]).toMatchObject({ start: 1.5, width: 2 });
  });

  it("a „sarokba” gomb a két hangfalat tükrösen 0,45 m-re teszi, akkor is, ha külön mozognak", () => {
    render();
    click(q("room-plan-mirror"));
    click(q("room-plan-corners"));
    expect(CORNER_DISTANCE).toBe(0.45);
    expect(layout().left).toEqual({ x: 0.45, y: 0.45, z: 0.9 });
    expect(layout().right).toEqual({ x: 3.55, y: 0.45, z: 0.9 });
    expect(text("room-plan-symmetry")).toContain("Szimmetrikus");
    expect(host.textContent).toContain("A mélyhangban a fordítás nem számít");
    key("room-plan-left", "ArrowRight");
    expect(layout().left.x).toBe(0.5);
    expect(layout().right.x).toBe(3.55);
  });

  it("a hangfalak a rajzon a hallgató felé fordulnak, tükrösen", () => {
    render();
    const angle = (p: string) => Number(/-?\d+/.exec(q(`room-plan-${p}-body`)!.getAttribute("transform")!)![0]);
    // Bal: a hallgató 1 m-rel jobbra és 2,5 m-rel hátrébb ül
    expect(angle("left")).toBe(-22);
    expect(angle("right")).toBe(22);
  });
});

describe("alignMeasured", () => {
  const freqs = [20, 40, 60, 100, 200, 300];
  it("a 40–200 Hz-es átlagokat egyezteti, az alakot nem változtatja, a mért sávon kívül nincs érték", () => {
    const calc = [5, 10, 12, 14, 12, 3];
    const s = alignMeasured({ label: "m", freqs: [30, 40, 60, 100, 200, 250], db: [0, -60, -58, -62, -60, 0] }, freqs, calc)!;
    expect(s.y).toEqual([null, 12, 14, 10, 12, null]);
  });
  it("ha a mérés nem fedi le a 40–200 Hz-et, nincs rárakás", () => {
    expect(alignMeasured({ label: "m", freqs: [80, 500], db: [0, 0] }, freqs, freqs)).toBeNull();
    expect(alignMeasured({ label: "m", freqs: [], db: [] }, freqs, freqs)).toBeNull();
  });
});

describe("a rajz tárolása", () => {
  it("mentés után ugyanazt olvassa vissza", () => {
    const st = useRoomPlanStore.getState();
    st.setSize("height", 3);
    st.movePlace("listener", { x: 1, y: 4, z: 1.2 });
    st.setChannel("right");
    st.addOpening();
    st.updateOpening(0, { start: 1.2, height: 2.1 });
    const { room, spots, mirror, channel, openings } = useRoomPlanStore.getState();
    expect(openings).toHaveLength(1);
    expect(readRoomPlan()).toEqual({ room, spots, mirror, channel, openings });
  });

  it("a 7b mentése (nyílás nélküli alak) betöltődik; a hibás nyílás kimarad, a szoba marad", () => {
    const { openings: _none, ...old } = { ...DEFAULT_ROOM_PLAN, room: { width: 4.5, depth: 6, height: 2.7 } };
    localStorage.setItem(ROOM_PLAN_STORAGE_KEY, JSON.stringify(old));
    expect(readRoomPlan()).toEqual({ ...old, openings: [] });
    const good = { wall: "back", start: 0.5, width: 1, height: 2 };
    localStorage.setItem(
      ROOM_PLAN_STORAGE_KEY,
      JSON.stringify({ ...old, openings: [{ wall: "mennyezet", start: 0, width: 1, height: 1 }, good, { ...good, width: "1" }] })
    );
    expect(readRoomPlan()).toEqual({ ...old, openings: [good] });
  });

  it.each([
    ["nem JSON", "{"],
    ["hiányzó hely", JSON.stringify({ room: DEFAULT_ROOM_PLAN.room, spots: { left: { dx: 0, y: 0, z: 0 } } })],
    ["értelmetlen méret", JSON.stringify({ ...DEFAULT_ROOM_PLAN, room: { width: 0, depth: 5, height: 2.6 } })],
    ["szövegként tárolt szám", JSON.stringify({ ...DEFAULT_ROOM_PLAN, room: { width: "4", depth: 5, height: 2.6 } })],
  ])("hibás tárolt adat (%s): az alaprajz", (_n, raw) => {
    localStorage.setItem(ROOM_PLAN_STORAGE_KEY, raw);
    expect(readRoomPlan()).toEqual(DEFAULT_ROOM_PLAN);
  });
});
