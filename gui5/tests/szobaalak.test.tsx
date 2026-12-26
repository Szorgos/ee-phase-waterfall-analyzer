/**
 * „Bármilyen alak · 3D” Szobarajz: a valódi tár, a valódi nézet és a valódi lecsengés-becslés. A mélyhang-számítást külön
 * teszt méri (`roomWave.test.ts`); itt a hook helyén ismert görbe áll. A 3D-könyvtár a tesztben nincs meg, ezért a nézet a
 * kiírt tartalékra vált. A szobák kitaláltak, kerek méretűek.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { FURNITURE_MODELS, FURNITURE_PALETTE } from "@/assets/furniture";
import { DECAY_BANDS, estimateDecay, FURNITURE, furnitureAbsorption, MATERIAL_ALPHA, measureShape } from "@/dsp/roomFurnish";
import { atDistance, nearestWalls, wallDistances } from "@/dsp/roomDistance";
import { insidePlan, rectangleShape, shapeArea, validateShape, wallAngle, type RoomShape } from "@/dsp/roomShape";
import { useAppStore } from "@/store/appStore";
import { RoomPlanView } from "@/views/measure/RoomPlanView";
import { fromRectangle, keepInside, readShapeRoom, ROOM_SHAPE_STORAGE_KEY, roomText, shapeKind, useRoomShapeStore } from "@/views/measure/roomShapeStore";
import { click, loadI18nAndRo, q } from "./measureHarness";

const freqs = Float64Array.from({ length: 60 }, (_, i) => 20 * 15 ** (i / 59));
const flat = (v: number) => Float64Array.from(freqs, () => v);
const calc = vi.hoisted(() => ({ issues: [] as unknown[] }));
vi.mock("@/views/measure/useShapeCurves", () => ({
  useShapeCurves: () => ({ curves: { freqs, left: flat(1), right: flat(2), both: flat(3) }, issues: calc.issues, busy: false, by: "cpu", failed: false }),
}));

const S = () => useRoomShapeStore.getState();
const L: RoomShape = {
  corners: [
    { x: 0, y: 0 },
    { x: 5, y: 0 },
    { x: 5, y: 3 },
    { x: 3, y: 3 },
    { x: 3, y: 6 },
    { x: 0, y: 6 },
  ],
  height: 2.5,
  slopes: [],
};
let host: HTMLDivElement;
let root: Root;

beforeEach(() => {
  loadI18nAndRo();
  (globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;
  Element.prototype.getBoundingClientRect = () => ({ left: 0, top: 0, right: 900, bottom: 500, width: 900, height: 500, x: 0, y: 0 }) as DOMRect;
  const ctx = new Proxy({} as Record<string, unknown>, { get: (o, k) => (k in o ? o[k as string] : k === "measureText" ? () => ({ width: 40 }) : () => undefined), set: (o, k, v) => ((o[k as string] = v), true) });
  HTMLCanvasElement.prototype.getContext = (() => ctx) as unknown as HTMLCanvasElement["getContext"];
  localStorage.clear();
  calc.issues = [];
  useAppStore.setState({ lang: "hu" });
  useRoomShapeStore.setState({ ...fromRectangle(), shape: rectangleShape(5, 6, 2.5), active: false, stage: "plan", dragging: false, selectedWall: 0, selectedFurniture: null, selectedPlace: null, placeWalls: {} });
  host = document.createElement("div");
  document.body.append(host);
  root = createRoot(host);
});
afterEach(() => {
  act(() => root.unmount());
  host.remove();
});

describe("a szoba alakja a tárban", () => {
  it("L alak: hat sarok, a helyek a szobán belül", () => {
    S().movePlace("listener", { x: 4.5, y: 5.5, z: 1 });
    S().usePreset("l");
    expect(shapeKind(S().shape.corners)).toBe("l");
    expect(validateShape(S().shape)).toEqual([]);
    const p = S().places.listener;
    expect(insidePlan(S().shape.corners, p.x, p.y)).toBe(true);
    S().usePreset("rect");
    expect(shapeKind(S().shape.corners)).toBe("rect");
  });
  it("új sarok és elvétel: a falak anyaga és a ferde mennyezet a jó falon marad", () => {
    S().setWallMaterial(2, "brick");
    S().setSlope(1, { low: 1.2, width: 1.4 });
    S().splitWall(1);
    expect(S().shape.corners).toHaveLength(5);
    expect(S().walls).toEqual([null, null, null, "brick", null]);
    expect(S().shape.slopes.map((s) => s.wall)).toEqual([1, 2]);
    S().removeCorner(2);
    expect(S().shape.corners).toEqual(rectangleShape(5, 6, 2.5).corners);
    expect(S().walls).toEqual([null, null, "brick", null]);
    expect(S().shape.slopes).toEqual([{ wall: 1, low: 1.2, width: 1.4 }]);
  });
  it("a fal hossza a derékszöget megtartja, az érvénytelen alak nem kerül be", () => {
    expect(S().setWallLength(0, 4)).toBe(true);
    expect(S().shape.corners).toEqual(rectangleShape(4, 6, 2.5).corners);
    const before = S().shape;
    expect(S().moveCorner(0, { x: 2, y: 8 })).toBe(false); // a két fal keresztezné egymást
    expect(S().shape).toBe(before);
  });
  it("bármilyen szög beállítható, a fal hossza közben megmarad", () => {
    for (const deg of [75, 118, 90]) {
      expect(S().setWallAngle(0, deg)).toBe(true);
      const c = S().shape.corners;
      expect(wallAngle(c, 0)).toBeCloseTo(deg, 0);
      expect(Math.hypot(c[2]!.x - c[1]!.x, c[2]!.y - c[1]!.y)).toBeCloseTo(6, 1);
    }
  });
  it("ívelt fal: a sugár nem lehet kisebb félkörnél; új sarokkal a két fele íves marad; visszaolvasható", () => {
    useRoomShapeStore.setState({ active: true });
    expect(S().setArc(2, { radius: 1 })).toBe(true);
    expect(S().shape.arcs).toEqual([{ wall: 2, radius: 2.5, out: true }]);
    expect(shapeKind(S().shape.corners, S().shape.arcs)).toBe("custom");
    const before = shapeArea(S().shape);
    S().splitWall(2);
    expect(S().shape.arcs?.map((s) => s.wall)).toEqual([2, 3]);
    expect(shapeArea(S().shape)).toBeCloseTo(before, 1);
    expect(readShapeRoom()!.shape).toEqual(S().shape);
    S().removeCorner(3);
    expect(S().shape.arcs?.map((s) => s.wall)).toEqual([2]);
    S().setArc(2, null);
    expect(shapeArea(S().shape)).toBeCloseTo(30, 6);
  });
  it("a ferde rész alá húzott hangfal nem kerül a mennyezet fölé", () => {
    S().setSlope(3, { low: 1, width: 2 });
    S().movePlace("left", { x: 0.2, y: 3, z: 2.4 });
    expect(S().places.left.z).toBeLessThan(1.2);
    expect(S().places.left.z).toBeGreaterThan(0.9);
  });
  it("a kívülre húzott pont a legközelebbi belső helyre kerül", () => {
    const p = keepInside(L, { x: 4.8, y: 4.5, z: 1 });
    expect(insidePlan(L.corners, p.x, p.y)).toBe(true);
    expect(Math.hypot(p.x - 4.8, p.y - 4.5)).toBeLessThan(1.7);
  });
  it("a kisebbre vett szobából nem lóg ki a bútor", () => {
    S().addFurniture("armchair");
    S().updateFurniture(0, { x: 4.8, y: 5.8 });
    S().setWallLength(0, 3);
    const f = S().furniture[0]!;
    expect(insidePlan(S().shape.corners, f.x, f.y)).toBe(true);
  });
  it("mentés és visszaolvasás; a hibás bejegyzés nem kerül be", () => {
    S().setActive(true);
    S().usePreset("l");
    S().setSlope(5, { low: 1.1 });
    S().addFurniture("sofa");
    S().setMaterial("floor", "carpetThick");
    const back = readShapeRoom()!;
    expect(back.shape).toEqual(S().shape);
    expect(back.furniture).toEqual(S().furniture);
    expect(back.floor).toBe("carpetThick");
    const raw = JSON.parse(localStorage.getItem(ROOM_SHAPE_STORAGE_KEY)!) as Record<string, unknown>;
    localStorage.setItem(ROOM_SHAPE_STORAGE_KEY, JSON.stringify({ ...raw, wall: "arany", furniture: [{ kind: "zongora", x: 1, y: 1 }, { kind: "lamp", x: 1, y: 1 }] }));
    expect(readShapeRoom()!.wall).toBe("plaster");
    expect(readShapeRoom()!.furniture.map((f) => f.kind)).toEqual(["lamp"]);
    localStorage.setItem(ROOM_SHAPE_STORAGE_KEY, "{hibás");
    expect(readShapeRoom()).toBeNull();
  });
});

describe("átjárók, fali elemek, mentés fájlba", () => {
  it("az átjáró a fal rövidülésekor beljebb húzódik, íves falról lekerül", () => {
    S().addOpening(1, false);
    S().updateOpening(0, { start: 5, width: 0.9 });
    expect(S().shape.openings).toEqual([{ wall: 1, start: 5, width: 0.9, height: 2, sill: 0, window: false }]);
    S().setWallLength(1, 4);
    expect(S().shape.openings![0]!.start).toBeCloseTo(3.1, 6);
    expect(validateShape(S().shape)).toEqual([]);
    S().setArc(1, {});
    expect(S().shape.openings).toBeUndefined();
  });
  it("új saroknál az átjáró a saját falrészén marad, a helye a szobában nem változik", () => {
    S().addOpening(1, false);
    S().updateOpening(0, { start: 4.2, width: 1 });
    S().splitWall(1);
    expect(S().shape.openings![0]).toMatchObject({ wall: 2, width: 1 });
    expect(S().shape.openings![0]!.start).toBeCloseTo(1.2, 6);
  });
  it("a fali panel a legközelebbi falra kerül, befelé fordul, és a szobával együtt mozog", () => {
    S().addFurniture("panel");
    S().updateFurniture(0, { x: 4.6, y: 2 });
    const f = S().furniture[0]!;
    expect(f.x).toBeCloseTo(5 - 0.03 - 0.005, 3);
    expect(f.turn).toBeCloseTo(90, 1);
    S().setWallLength(0, 4);
    expect(S().furniture[0]!.x).toBeCloseTo(3.965, 3);
  });
  it("a fájlba mentett szoba változatlanul betölthető; idegen fájl nem ront el semmit", () => {
    S().usePreset("l");
    S().addOpening(1, true);
    S().addFurniture("cornerSofa");
    S().updateFurniture(0, { width: 2.2, depth: 1.8, color: "orange" });
    S().setColor("floor", "red");
    const text = roomText(S());
    const { shape, furniture, colors } = S();
    S().usePreset("rect");
    S().removeFurniture(0);
    expect(S().load("{}")).toBe(false);
    expect(S().load("nem json")).toBe(false);
    expect(S().furniture).toEqual([]);
    expect(S().load(text)).toBe(true);
    expect({ shape: S().shape, furniture: S().furniture, colors: S().colors }).toEqual({ shape, furniture, colors });
  });
  it("a sarokkanapé elnyelése csak a két szára után jár", () => {
    const a = furnitureAbsorption({ kind: "cornerSofa", x: 0, y: 0, turn: 0, width: 2.4, depth: 1.9 });
    expect(a[3]! / FURNITURE.cornerSofa.absorb[3]).toBeCloseTo(2.4 * 0.9 + 0.9 * 1, 6);
  });
});

describe("a lecsengés becslése", () => {
  const surfaces = { wall: "plaster", floor: "laminate", ceiling: "plaster" } as const;
  it("a téglalap térfogata és felülete a kézi számítással egyezik", () => {
    const m = measureShape(rectangleShape(5, 6, 2.5));
    expect(m.volume).toBeCloseTo(75, 0);
    expect(m.floor).toBeCloseTo(30, 0);
    expect(m.walls.reduce((a, b) => a + b, 0)).toBeCloseTo(55, 0);
  });
  it("a padló cseréje pontosan annyival növeli az elnyelést, amennyit a táblázat ad", () => {
    // Zengőtér-képlet: elnyelés = 0,161 · térfogat / idő; az állandó veszteség a különbségből kiesik
    const room = rectangleShape(5, 6, 2.5);
    const hard = estimateDecay(room, { walls: [], ...surfaces }, []);
    const soft = estimateDecay(room, { walls: [], ...surfaces, floor: "carpetThick" }, []);
    DECAY_BANDS.forEach((_, i) => {
      const more = 0.161 * 75 * (1 / soft.empty[i]! - 1 / hard.empty[i]!);
      expect(more).toBeCloseTo(30 * (MATERIAL_ALPHA.carpetThick[i]! - MATERIAL_ALPHA.laminate[i]!), 1);
    });
  });
  it("bútorral és szőnyeggel rövidebb, és magas hangon többet segít, mint 125 Hz-en", () => {
    const d = estimateDecay(rectangleShape(5, 6, 2.5), { walls: [], ...surfaces }, [
      { kind: "rug", x: 2.5, y: 3, turn: 0, width: 3 },
      { kind: "curtain", x: 2.5, y: 0.1, turn: 0, width: 3 },
      { kind: "armchair", x: 1, y: 4, turn: 0 },
    ]);
    const cut = d.bands.map((_, i) => 1 - d.furnished[i]! / d.empty[i]!);
    expect(cut.every((c) => c > 0)).toBe(true);
    expect(cut.at(-1)!).toBeGreaterThan(cut[0]! + 0.1);
  });
  it("a szélesebb függöny arányosan többet nyel el", () => {
    const a = furnitureAbsorption({ kind: "curtain", x: 0, y: 0, turn: 0, width: 1 });
    const b = furnitureAbsorption({ kind: "curtain", x: 0, y: 0, turn: 0, width: 3 });
    expect(b[3]! / a[3]!).toBeCloseTo(3, 5);
    expect(FURNITURE.curtain.width).toBeDefined();
  });
});

describe("a bútormodellek", () => {
  it.each(Object.entries(FURNITURE_MODELS))("%s: ép csúcs-, háromszög- és színadat", (_, m) => {
    const raw = atob(m.data);
    const ix = atob(m.index);
    expect(raw.length).toBe(m.verts * 10);
    expect(ix.length % 6).toBe(0);
    for (let i = 0; i < ix.length; i += 2) expect(ix.charCodeAt(i) + 256 * ix.charCodeAt(i + 1)).toBeLessThan(m.verts);
    for (let i = 0; i < m.verts; i++) expect(raw.charCodeAt(i * 10 + 9)).toBeLessThan(FURNITURE_PALETTE.length);
  });
});

describe("a nézet", () => {
  const render = () => act(() => root.render(<RoomPlanView />));
  const pick = (id: string, value: string) =>
    act(() => {
      const el = q(id) as HTMLSelectElement;
      Object.getOwnPropertyDescriptor(HTMLSelectElement.prototype, "value")!.set!.call(el, value);
      el.dispatchEvent(new Event("change", { bubbles: true }));
    });
  it("a téglalap szoba az alap; a váltó oda-vissza visz, és megjegyzi", () => {
    render();
    expect(q("room-plan")).not.toBeNull();
    click(q("room-mode-shape"));
    expect(q("shape-room")).not.toBeNull();
    expect(localStorage.getItem("aqulify_room_shape_active")).toBe("1");
    click(q("room-mode-rect"));
    expect(q("room-plan")).not.toBeNull();
    expect(q("shape-room")).toBeNull();
  });
  it("kimondja, hogy számított, és nem helyettesíti a mérést; a lecsengés becslés", () => {
    useRoomShapeStore.setState({ active: true });
    render();
    const s = q("shape-room")!.textContent ?? "";
    expect(q("shape-calculated")!.textContent).toBe("Számított, nem mért");
    expect(s).toContain("nem helyettesíti a mérőmikrofonos mérést");
    expect(s).toContain("Becslés");
    expect(s).not.toMatch(/shape\.|roomplan\./);
  });
  it("ferde mennyezet be- és kikapcsolása a kijelölt falon", () => {
    useRoomShapeStore.setState({ active: true });
    render();
    click(q("shape-next-wall"));
    click(q("shape-slope"));
    expect(S().shape.slopes.map((s) => s.wall)).toEqual([1]);
    expect(q("shape-slope-low")).not.toBeNull();
    click(q("shape-slope"));
    expect(S().shape.slopes).toEqual([]);
  });
  it("ívelt fal bekapcsolása, iránya és rajza", () => {
    useRoomShapeStore.setState({ active: true });
    render();
    const straight = q("shape-wall-0")!.getAttribute("points")!.split(" ").length;
    click(q("shape-arc"));
    expect(S().shape.arcs).toEqual([{ wall: 0, radius: 5, out: true }]);
    expect(straight).toBe(2);
    expect(q("shape-wall-0")!.getAttribute("points")!.split(" ").length).toBeGreaterThan(4);
    click(q("shape-arc-in"));
    expect(S().shape.arcs![0]!.out).toBe(false);
    click(q("shape-arc"));
    expect(S().shape.arcs).toEqual([]);
  });
  it("elnyelés nézet: számol, helyeket mutat, és a próbapanel hatása a lecsengésen látszik", async () => {
    useRoomShapeStore.setState({ active: true, stage: "heat" });
    render();
    const until = async (ok: () => boolean) => {
      for (let i = 0; i < 600 && !ok(); i++) await act(async () => void (await new Promise((r) => setTimeout(r, 100))));
      expect(ok()).toBe(true);
    };
    // Előbb megkérdezi a hőmérsékletet; Fahrenheitben is megadható
    expect(q("shape-start")).not.toBeNull();
    expect(q("shape-spot-row-0")).toBeNull();
    click(q("shape-temperature-F"));
    expect((q("shape-temperature-value") as HTMLInputElement).value).toBe("69.8");
    click(q("shape-start"));
    expect(S().celsius).toBeCloseTo(21, 6);
    expect(S().unit).toBe("F");
    await until(() => q("shape-spot-row-0") !== null);
    expect(q("shape-heat-state")!.textContent).toContain("processzor");
    expect(q("shape-decay")!.getAttribute("data-source")).toBe("rays");
    expect(q("shape-room")!.textContent).not.toMatch(/shape\.|roomplan\./);
    click(q("shape-own-try"));
    await until(() => q("shape-tried-clear") !== null && q("shape-decay")!.querySelectorAll('i[data-kind="full"]').length > 0);
    click(q("shape-tried-clear"));
    expect(q("shape-tried-clear")).toBeNull();
  }, 120000);
  it("átjáró hozzáadása és elvétele, színek, bútorméret a felületről", () => {
    useRoomShapeStore.setState({ active: true });
    render();
    click(q("shape-add-door"));
    expect(S().shape.openings).toHaveLength(1);
    expect(q("shape-opening-0")).not.toBeNull();
    click(q("shape-opening-0-remove"));
    expect(S().shape.openings).toBeUndefined();
    click(q("shape-color-floor-red"));
    expect(S().colors.floor).toBe("red");
    pick("shape-add-furniture", "panel");
    expect(q("shape-thing-z")).not.toBeNull();
    expect(q("shape-thing-turn")).toBeNull();
    click(q("shape-thing-color-white"));
    expect(S().furniture[0]!.color).toBe("white");
  });
  it("bútor hozzáadása, forgatása, elvétele; falanyag választása", () => {
    useRoomShapeStore.setState({ active: true });
    render();
    pick("shape-add-furniture", "shelf");
    expect(S().furniture.map((f) => f.kind)).toEqual(["shelf"]);
    expect(q("shape-thing-width")).not.toBeNull();
    click(q("shape-thing-turn"));
    expect(S().furniture[0]!.turn).toBe(45);
    click(q("shape-thing-remove"));
    expect(S().furniture).toEqual([]);
    pick("shape-wall-material", "brick");
    expect(S().walls[0]).toBe("brick");
    pick("shape-wall-material", "");
    expect(S().walls[0]).toBeNull();
  });
  it("túl közeli hangfalnál a görbe helyén az ok áll", () => {
    calc.issues = [{ code: "tooClose", place: "left", min: 0.3 }];
    useRoomShapeStore.setState({ active: true });
    render();
    expect(q("shape-room")!.textContent).toContain("0,3");
  });
  it("3D-könyvtár nélkül a felülnézet és a számítás megmarad", async () => {
    useRoomShapeStore.setState({ active: true, stage: "3d" });
    render();
    await act(async () => {
      for (let i = 0; i < 4; i++) {
        await new Promise((r) => setTimeout(r, 20));
        for (const s of document.querySelectorAll("script[data-aq-three]")) s.dispatchEvent(new Event("error"));
      }
    });
    expect(q("shape-chart")).not.toBeNull();
    expect(q("shape-3d")!.textContent).toContain("nem érhető el");
  });
});

describe("pontos hely: távolság a két legközelebbi faltól", () => {
  const D = (shape: RoomShape, p: { x: number; y: number }, walls?: number[]) => wallDistances(shape, p, walls).map((d) => [d.wall, +d.distance.toFixed(3)]);
  it("téglalapban és L alakban a jó falakat méri; a beugró mögötti falat nem", () => {
    expect(D(rectangleShape(5, 6, 2.5), { x: 0.65, y: 0.5 })).toEqual([[0, 0.5], [3, 0.65]]);
    // Az L hátsó szárában: a 4. fal (x = 3) közelebb van, mint a túloldali; az 1. falat a pont nem „látja” elsőként
    expect(D(L, { x: 2.4, y: 5.5 })).toEqual([[3, 0.6], [4, 0.5]]);
    // A belső sarokkal szemben a 3. fal (y = 3) a jobb szárhoz tartozik, a bal szárból nem mérünk hozzá
    expect(nearestWalls(L, { x: 1.4, y: 3.2 })).not.toContain(2);
  });
  it("a beírt távolság csak a kért falat változtatja, ferde falnál is", () => {
    const skew: RoomShape = { corners: [{ x: 0, y: 0 }, { x: 5, y: 0 }, { x: 4, y: 4 }, { x: 0, y: 4 }], height: 2.5, slopes: [] };
    const p = { x: 3.6, y: 0.8 };
    const walls = nearestWalls(skew, p);
    expect(walls).toEqual([0, 1]);
    const to = atDistance(skew, p, walls, 1, 0.75);
    expect(D(skew, to, walls)).toEqual([[0, 0.8], [1, 0.75]]);
  });
  it("a határok a szobán belül tartanak", () => {
    for (const d of wallDistances(L, { x: 4, y: 1 })) {
      for (const v of [d.min, d.max]) {
        const q = atDistance(L, { x: 4, y: 1 }, nearestWalls(L, { x: 4, y: 1 }), d.wall, v);
        expect(insidePlan(L.corners, q.x, q.y)).toBe(true);
      }
      expect(d.min).toBeCloseTo(0.05, 6);
    }
  });
  it("ívelt faltól nem mér; a maradék falakkal is működik", () => {
    const arc: RoomShape = { ...rectangleShape(5, 6, 2.5), arcs: [{ wall: 0, radius: 5, out: true }] };
    expect(D(arc, { x: 0.65, y: 0.5 }).map(([w]) => w)).toEqual([2, 3]);
  });
  it("a tárban: beírás után ugyanazokat a falakat méri, húzás után újra a legközelebbieket; a magasság a mennyezet alatt marad", () => {
    S().movePlace("left", { x: 0.65, y: 0.5, z: 1 });
    S().setPlaceDistance("left", 3, 4.2);
    expect(S().places.left).toEqual({ x: 4.2, y: 0.5, z: 1 });
    expect(D(S().shape, S().places.left, S().placeWalls.left)).toEqual([[0, 0.5], [3, 4.2]]);
    S().movePlace("left", S().places.left);
    expect(S().placeWalls.left).toBeUndefined();
    expect(nearestWalls(S().shape, S().places.left)).toEqual([0, 1]);
    S().setPlaceHeight("left", 9);
    expect(S().places.left.z).toBeCloseTo(2.48, 6);
    S().setPlaceDistance("left", 1, 1);
    S().usePreset("l");
    expect(S().placeWalls).toEqual({});
  });
  it("a kártyán beírt szám odateszi a hangfalat, gépelés közben a mezők a helyükön maradnak, és a rajz mutatja a távolságot", () => {
    useRoomShapeStore.setState({ active: true });
    S().movePlace("left", { x: 0.65, y: 0.5, z: 1 });
    act(() => root.render(<RoomPlanView />));
    const field = q("shape-places-left-w3") as HTMLInputElement;
    expect(field.value).toBe("0.65");
    expect(q("shape-places-left")!.textContent).toBe("Bal hangfal1. faltól4. faltólpadlótól");
    expect(q("shape-dims")).toBeNull();
    act(() => field.focus());
    expect(q("shape-dims")!.textContent).toBe("0,50 m0,65 m");
    for (const text of ["4", "4.", "4.2"]) {
      act(() => {
        Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(field, text);
        field.dispatchEvent(new Event("input", { bubbles: true }));
      });
      expect(q("shape-places-left-w3")).toBe(field);
    }
    expect(S().places.left.x).toBeCloseTo(4.2, 6);
    expect(S().places.left.y).toBeCloseTo(0.5, 6);
    expect(q("shape-dims")!.textContent).toBe("0,50 m4,20 m");
    expect(q("shape-wall-3")!.parentElement!.textContent).toContain("4. fal");
    expect(q("shape-room")!.textContent).not.toMatch(/shape\.|roomplan\./);
  });
});
