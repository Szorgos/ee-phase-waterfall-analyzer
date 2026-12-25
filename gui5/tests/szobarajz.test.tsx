/**
 * Szobarajz-nézet (mérőterv, 7b): a valódi komponens, a valódi tár és a valódi számítás. A jsdom nem rajzol, ezért a
 * vászon mindent elnyelő környezetet kap, és a rajz kerete 560 × 384 px (1 rajzegység = 1 px).
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import * as roomField from "@/dsp/roomField";
import * as roomOpening from "@/dsp/roomOpening";
import { useAppStore } from "@/store/appStore";
import { placeLabelSpots, planGeometry } from "@/views/measure/RoomPlanDrawing";
import { longHex } from "@/views/measure/RoomPlanMap";
import { alignMeasured, DRAFT_DRAG_VOLUME, RoomPlanView, type RoomPlanViewProps } from "@/views/measure/RoomPlanView";
import {
  CORNER_DISTANCE,
  DEFAULT_ROOM_PLAN,
  planLayout,
  planOpenings,
  readRoomPlan,
  ROOM_PLAN_STORAGE_KEY,
  SAME_CORNER_MIN_GAP,
  useRoomPlanStore,
} from "@/views/measure/roomPlanStore";
import { click, loadI18nAndRo, q } from "./measureHarness";

const compute = vi.spyOn(roomOpening, "computeRoomCurves");
const computeField = vi.spyOn(roomField, "computeRoomField");

let host: HTMLDivElement;
let root: Root;

const ctx = new Proxy({} as Record<string, unknown>, {
  get: (o, k) => (k in o ? o[k as string] : k === "measureText" ? () => ({ width: 40 }) : k === "createImageData" ? (w: number, h: number) => ({ data: new Uint8ClampedArray(4 * w * h) }) : () => undefined),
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
  useRoomPlanStore.setState({ ...DEFAULT_ROOM_PLAN, dragging: false, map: "off", mapFreq: 60 });
  compute.mockClear();
  computeField.mockClear();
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
    expect(text("room-plan-not-replace")).toBe("Tájékoztató számítás: nem helyettesíti a mérőmikrofonos mérést.");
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
    pointer("room-plan-opening-0-start-handle", "pointerdown", 400, 200);
    pointer("room-plan-opening-0-start-handle", "pointermove", 400, 200 - s);
    pointer("room-plan-opening-0-start-handle", "pointerup", 400, 200 - s);
    expect(openings()[0]).toMatchObject({ start: 2, width: 3 });
    key("room-plan-opening-0-end-handle", "ArrowUp");
    expect(openings()[0]).toMatchObject({ start: 2, width: 2.95 });
    key("room-plan-opening-0-move", "ArrowUp", true);
    expect(openings()[0]).toMatchObject({ start: 1.99, width: 2.95 });
    key("room-plan-opening-0-move", "ArrowLeft");
    expect(openings()[0]).toMatchObject({ start: 1.99, width: 2.95 });
  });

  it("minden vezérlő azonosítója egyszer szerepel (a rajz fogója és a táblázat mezője is „start” volt)", () => {
    render();
    click(q("room-plan-opening-add"));
    const all = [...host.querySelectorAll("[data-testid]")].map((e) => e.getAttribute("data-testid")!);
    expect(all.filter((id, i) => id.startsWith("room-plan-opening") && all.indexOf(id) !== i)).toEqual([]);
    expect(q("room-plan-opening-0-start")!.tagName).toBe("INPUT");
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

describe("hullámtérkép", () => {
  const listener = () => text("room-plan-map-listener");
  const field = async (n: number) => {
    await act(async () => {
      await vi.waitFor(() => expect(computeField.mock.calls.length).toBeGreaterThanOrEqual(n), { timeout: 20000 });
      await new Promise((r) => setTimeout(r, 0));
    });
  };
  const setReduced = (on: boolean) => {
    window.matchMedia = ((query: string) => ({
      matches: on && query.includes("reduced-motion"),
      media: query,
      addEventListener: () => undefined,
      removeEventListener: () => undefined,
    })) as unknown as typeof window.matchMedia;
  };
  const original = window.matchMedia;
  afterEach(() => {
    window.matchMedia = original;
  });

  it("alapból ki van kapcsolva, és nem számol; bekapcsolva végig ott a „Számított, nem mért”, és nem mentődik", async () => {
    render();
    expect(q("room-plan-map-canvas")).toBeNull();
    expect(q("room-plan-map-freq")).toBeNull();
    expect(computeField).not.toHaveBeenCalled();
    click(q("room-plan-map-level"));
    expect(text("room-plan-map-calculated")).toBe("Számított, nem mért");
    await field(1);
    expect(q("room-plan-map-canvas")).not.toBeNull();
    expect(host.innerHTML).not.toContain("roomplan.");
    key("room-plan-listener", "ArrowUp");
    expect(saved()).not.toHaveProperty("map");
    click(q("room-plan-map-off"));
    expect(q("room-plan-map-canvas")).toBeNull();
    expect(q("room-plan-map-calculated")).toBeNull();
  });

  it("a hallgató szintje szövegesen a görbe értéke; húzás közben azonnal, új térszámítás nélkül követi", async () => {
    render();
    act(() => useRoomPlanStore.getState().setMapFreq(34.5));
    click(q("room-plan-map-level"));
    await field(1);
    const curveDb = () => {
      const r = roomOpening.computeRoomCurves(layout(), [], 0.5);
      if (!r.ok) throw new Error("hiba");
      const i = r.curves.freqs.findIndex((f) => f >= 34.5);
      return r.curves.both[i]!;
    };
    const shown = () => Number(/: ([+−]?\d+) dB/.exec(listener())![1]!.replace("−", "-"));
    expect(listener()).toContain("A hallgatónál 34,5 Hz-en: ");
    expect(Math.abs(shown() - curveDb())).toBeLessThan(1.2);
    const s = 304 / 5;
    pointer("room-plan-listener", "pointerdown", 280, 200);
    pointer("room-plan-listener", "pointermove", 280, 200 + 1.7 * s);
    expect(listener()).toContain("kiemelés");
    expect(Math.abs(shown() - curveDb())).toBeLessThan(1.2);
    pointer("room-plan-listener", "pointermove", 280, 200 - 0.6 * s);
    expect(listener()).toMatch(/kioltás|halkabb/);
    expect(q("room-plan-map-listener")!.getAttribute("aria-live")).toBe("off");
    pointer("room-plan-listener", "pointerup", 280, 200);
    expect(computeField).toHaveBeenCalledTimes(1);
  });

  it("a hangfal, a hangfalválasztó és a hang változása új teret kér, a szóló hangfalakkal és a nyílással", async () => {
    render();
    click(q("room-plan-map-level"));
    await field(1);
    click(q("room-plan-ch-left"));
    await field(2);
    expect(computeField.mock.calls.at(-1)![0].speakers).toEqual([layout().left]);
    type("room-plan-map-freq", "72.5");
    await field(3);
    expect(text("room-plan-map-hz")).toBe("72,5 Hz");
    expect(computeField.mock.calls.at(-1)![0].freq).toBe(72.5);
    click(q("room-plan-opening-add"));
    await field(4);
    expect(computeField.mock.calls.at(-1)![0].openings).toEqual(planOpenings(useRoomPlanStore.getState()));
  });

  it("a görbére kattintva a legközelebbi csúcs vagy gödör hangja lesz a térképé; 200 Hz fölött és kikapcsolva nem", async () => {
    render();
    // A grafikon kerete 560 px széles: 50 px bal és 12 px jobb margó
    const xOf = (f: number) => 50 + (498 * Math.log(f / 20)) / Math.log(300 / 20);
    const chartClick = (f: number) => {
      const target = q("room-plan-chart-wrap")!;
      act(() => {
        target.dispatchEvent(new MouseEvent("click", { bubbles: true, clientX: xOf(f), clientY: 100 }));
      });
    };
    chartClick(100);
    expect(useRoomPlanStore.getState().mapFreq).toBe(60);
    click(q("room-plan-map-level"));
    await field(1);
    const r = roomOpening.computeRoomCurves(layout(), [], 0.5);
    if (!r.ok) throw new Error("hiba");
    const { freqs, both } = r.curves;
    const peak = freqs.findIndex((f, i) => f > 25 && f < 150 && both[i]! > both[i - 1]! && both[i]! > both[i + 1]!);
    chartClick(freqs[peak]! * 1.01);
    expect(Math.abs(useRoomPlanStore.getState().mapFreq - freqs[peak]!)).toBeLessThanOrEqual(0.25);
    const before = useRoomPlanStore.getState().mapFreq;
    chartClick(250);
    expect(useRoomPlanStore.getState().mapFreq).toBe(before);
    act(() => useRoomPlanStore.getState().setMapFreq(900));
    expect(useRoomPlanStore.getState().mapFreq).toBe(200);
  });

  it("a hullám lejátszható és megállítható; csökkentett mozgásnál állóképpel indul", async () => {
    const raf = vi.spyOn(window, "requestAnimationFrame");
    setReduced(true);
    render();
    click(q("room-plan-map-wave"));
    await field(1);
    expect(q("room-plan-map-canvas")).not.toBeNull();
    expect(text("room-plan-map-play")).toBe("Lejátszás");
    expect(raf).not.toHaveBeenCalled();
    click(q("room-plan-map-play"));
    expect(text("room-plan-map-play")).toBe("Szünet");
    expect(raf).toHaveBeenCalled();
    click(q("room-plan-map-play"));
    expect(text("room-plan-map-play")).toBe("Lejátszás");
    expect(text("room-plan-map-legend")).toContain("+nyomás");
    expect(text("room-plan-map-legend")).toContain("−szívás");
    raf.mockRestore();
  });

  it("az építéskor lerövidített témaszín (#fff) is a helyes szín", () => {
    expect(longHex(" #fff ")).toBe("#ffffff");
    expect(longHex("#1B2c3d")).toBe("#1B2c3d");
    expect(longHex("")).toBeNull();
    expect(longHex("rgb(1, 2, 3)")).toBeNull();
  });

  it("a mutató alatti szint kiolvasható; a hangfalhoz túl közeli hallgatónál szint helyett az ok látszik", async () => {
    render();
    click(q("room-plan-map-level"));
    await field(1);
    pointer("room-plan-drawing", "pointermove", 200, 300);
    expect(text("room-plan-map-hover")).toMatch(/^[+−]?\d+ dB$/);
    pointer("room-plan-drawing", "pointermove", 20, 300);
    expect(q("room-plan-map-hover")).toBeNull();
    type("room-plan-listener-y", "0.8");
    type("room-plan-listener-x", "1.2");
    expect(listener()).toContain("túl közel van ehhez: Bal hangfal");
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

/**
 * A tulajdonos megjegyzései a win-proba-540a próbacsomagra (2026-12-24), Szobarajz: P5 a nyílás korlátjának
 * kimondása, P6 a közel álló jelek feliratai, P7 mindkét hangfal ugyanahhoz a sarokhoz.
 */
describe("próba 540a: P5–P7", () => {
  const openings = () => planOpenings(useRoomPlanStore.getState());
  /** A nyílás táblázatbeli számmezője (a rajz fogantyúja ugyanezt az azonosítót viseli, ezért szűkítünk a mezőre). */
  const field = (id: string) => host.querySelector<HTMLInputElement>(`input[data-testid="${id}"]`)!;
  const type = (id: string, value: string) =>
    act(() => {
      Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(field(id), value);
      field(id).dispatchEvent(new Event("input", { bubbles: true }));
    });
  /** A mező elhagyása: a közös számmező ekkor vágja a határra a tartományon kívüli értéket. */
  const blur = (id: string) =>
    act(() => {
      field(id).dispatchEvent(new FocusEvent("focusout", { bubbles: true }));
    });
  const limit = () => q("room-plan-opening-limit")?.textContent ?? null;

  it("P5: a nem elférő szélességnél a mező a határra áll, és kimondja a határt meg az okát; érvényes értékre eltűnik", () => {
    render();
    click(q("room-plan-opening-add"));
    // jobb fal (5,00 m), a nyílás 1,50 m-nél kezdődik és 2,00 m széles
    expect(openings()[0]).toMatchObject({ wall: "right", start: 1.5, width: 2 });
    expect(limit()).toBeNull();
    type("room-plan-opening-0-width", "4.2");
    // gépelés közben még nincs átírás és nincs üzenet
    expect(openings()[0]!.width).toBe(2);
    expect(limit()).toBeNull();
    blur("room-plan-opening-0-width");
    expect(openings()[0]!.width).toBe(3.5);
    expect(field("room-plan-opening-0-width").value).toBe("3.50");
    expect(q("room-plan-opening-limit")!.getAttribute("role")).toBe("status");
    expect(limit()).toBe(
      "Nyílás: 4,20 m szélesen nem fér el. A fal 5,00 m hosszú, a nyílás 1,50 m-nél kezdődik, ezért legfeljebb 3,50 m széles lehet. Szélesebb nyíláshoz előbb a kezdetét állítsd kisebbre."
    );
    // érvényes érték: az üzenet eltűnik
    type("room-plan-opening-0-width", "1.2");
    expect(openings()[0]!.width).toBe(1.2);
    expect(limit()).toBeNull();
  });

  it("P5: a kezdet, a magasság és a túl kicsi érték korlátja is szövegesen megjelenik", () => {
    render();
    click(q("room-plan-opening-add"));
    type("room-plan-opening-0-start", "4.5");
    blur("room-plan-opening-0-start");
    expect(openings()[0]!.start).toBe(3);
    expect(limit()).toBe(
      "Nyílás: 4,50 m-nél nem kezdődhet. A fal 5,00 m hosszú, a nyílás 2,00 m széles, ezért legfeljebb 3,00 m-nél kezdődhet."
    );
    type("room-plan-opening-0-height", "9");
    blur("room-plan-opening-0-height");
    expect(openings()[0]!.height).toBe(2.6);
    expect(limit()).toBe("Nyílás: 9,00 m magas nem lehet, mert a szoba belmagassága 2,60 m.");
    type("room-plan-opening-0-width", "0.1");
    blur("room-plan-opening-0-width");
    expect(openings()[0]!.width).toBe(0.3);
    expect(limit()).toBe("Nyílás: 0,10 m túl kevés, a legkisebb megadható érték 0,30 m.");
    // a nyílás törlésével az üzenet is eltűnik
    click(q("room-plan-opening-0-remove"));
    expect(limit()).toBeNull();
  });

  const boxes = (lay: ReturnType<typeof layout>) => {
    const spots = placeLabelSpots(lay, { left: "Bal hangfal", right: "Jobb hangfal", listener: "Hallgató" });
    const { s, x0, y0 } = planGeometry(lay.room);
    const mark = (p: "left" | "right" | "listener") => {
      const px = x0 + lay[p].x * s;
      const py = y0 + lay[p].y * s;
      return [px - 15, py - 15, px + 15, py + 15];
    };
    return { spots, mark };
  };
  const hit = (a: readonly number[], b: readonly number[]) => a[0]! < b[2]! && b[0]! < a[2]! && a[1]! < b[3]! && b[1]! < a[3]!;
  const PLACES = ["left", "right", "listener"] as const;

  it("P6: alaphelyzetben minden felirat a jele alatt van középen, a hátsó falnál fölötte (ahogy eddig)", () => {
    const { spots } = boxes(layout());
    for (const p of PLACES) expect(spots[p], p).toMatchObject({ x: 0, y: 27, anchor: "middle" });
    useRoomPlanStore.getState().movePlace("listener", { x: 2, y: 4.9, z: 1.1 });
    expect(boxes(layout()).spots.listener).toMatchObject({ x: 0, y: -17, anchor: "middle" });
  });

  it.each([
    ["mindkét hangfal a jobb elülső sarok közelében, a hallgató mellettük", { width: 5.1, depth: 4.08, height: 2.7 }, [4.18, 0.3], [4.8, 0.97], [3.87, 1.21]],
    ["két hangfal fél méterre egymástól, a hallgató közvetlenül mögöttük", { width: 4, depth: 5, height: 2.6 }, [1.75, 0.7], [2.25, 0.7], [2, 1.2]],
    ["minden a bal hátsó sarokban", { width: 4, depth: 5, height: 2.6 }, [0.3, 4.2], [0.9, 4.6], [0.5, 4.75]],
  ] as const)("P6: közel álló jeleknél a feliratok nem fedik egymást és a másik jelét (%s)", (_n, room, l, r, h) => {
    const st = useRoomPlanStore.getState();
    for (const f of ["width", "depth", "height"] as const) st.setSize(f, room[f]);
    st.setMirror(false);
    st.movePlace("left", { x: l[0], y: l[1], z: 0.95 });
    st.movePlace("right", { x: r[0], y: r[1], z: 0.95 });
    st.movePlace("listener", { x: h[0], y: h[1], z: 1.15 });
    const lay = layout();
    const { spots, mark } = boxes(lay);
    for (const a of PLACES) {
      for (const b of PLACES) {
        if (a === b) continue;
        expect(hit(spots[a].box, mark(b)), `${a} felirata ${b} jelén`).toBe(false);
        if (a < b) expect(hit(spots[a].box, spots[b].box), `${a} és ${b} felirata`).toBe(false);
      }
    }
    // a rajz ugyanezt a helyet használja
    render();
    for (const p of PLACES) {
      const el = q(`room-plan-${p}-label`)!;
      expect(Number(el.getAttribute("x"))).toBe(spots[p].x);
      expect(Number(el.getAttribute("y"))).toBe(spots[p].y);
      expect(el.getAttribute("text-anchor")).toBe(spots[p].anchor);
    }
    expect(q("room-plan-right-label")!.textContent).toBe("Jobb hangfal");
  });

  it("P7: „Mindkettő a jobb elülső sarokhoz”: a jobb hangfal a sarokban, a bal mellette; a tükrös mozgatás kikapcsol", () => {
    render();
    expect((q("room-plan-mirror") as HTMLInputElement).checked).toBe(true);
    expect(q("room-plan-corner-right")!.textContent).toBe("Mindkettő a jobb elülső sarokhoz");
    expect(q("room-plan-corner-left")!.textContent).toBe("Mindkettő a bal elülső sarokhoz");
    expect(q("room-plan-corner-right")!.getAttribute("title")).toContain("A tükrös mozgatás kikapcsol.");
    // a meglévő gomb és a felirata megmaradt
    expect(q("room-plan-corners")!.textContent).toBe("Hangfalak a sarokba (0,45 m-re a falaktól)");
    click(q("room-plan-corner-right"));
    // 4 m széles szoba, a két hangfal 2 m-re volt egymástól: legfeljebb a középvonalig (1,55 m)
    expect(layout().right).toEqual({ x: 3.55, y: 0.45, z: 0.9 });
    expect(layout().left).toEqual({ x: 2, y: 0.45, z: 0.9 });
    expect((q("room-plan-mirror") as HTMLInputElement).checked).toBe(false);
    expect(useRoomPlanStore.getState().mirror).toBe(false);
    // a hallgató nem mozdul, és a rajz el van mentve
    expect(layout().listener).toEqual({ x: 2, y: 3.2, z: 1.1 });
    expect(readRoomPlan().spots.right.dx).toBe(1.55);
    expect(readRoomPlan().mirror).toBe(false);
    // külön mozognak tovább
    key("room-plan-left", "ArrowLeft");
    expect(layout().left.x).toBe(1.95);
    expect(layout().right.x).toBe(3.55);
  });

  it("P7: a bal sarokhoz a bal hangfal a külső; a mostani távolságuk megmarad, de legalább 0,6 m", () => {
    render();
    const st = useRoomPlanStore.getState();
    st.setMirror(false);
    st.movePlace("left", { x: 2.4, y: 1, z: 0.8 });
    st.movePlace("right", { x: 3.2, y: 1.6, z: 1 });
    click(q("room-plan-corner-left"));
    expect(layout().left).toEqual({ x: 0.45, y: 0.45, z: 0.8 });
    expect(layout().right).toEqual({ x: 1.25, y: 0.45, z: 1 });
    click(q("room-plan-corner-right"));
    expect(layout().right).toEqual({ x: 3.55, y: 0.45, z: 1 });
    expect(layout().left).toEqual({ x: 2.75, y: 0.45, z: 0.8 });
    // egymáson álló hangfalak: a legkisebb távolság
    st.movePlace("left", { x: 2, y: 1, z: 0.8 });
    st.movePlace("right", { x: 2.1, y: 1, z: 1 });
    click(q("room-plan-corner-left"));
    expect(SAME_CORNER_MIN_GAP).toBe(0.6);
    expect(layout().left.x).toBe(0.45);
    expect(layout().right.x).toBe(1.05);
    // a „két sarokba” gomb továbbra is a két külön sarkot adja
    click(q("room-plan-corners"));
    expect(layout().left.x).toBe(0.45);
    expect(layout().right.x).toBe(3.55);
  });
});