/**
 * Szobarajz „Elnyelés”: a hang útjai (`roomPaths`), a foltok a panelek nélküli szobán (`roomAbsorb`), és a mozgó
 * látvány állapotai a csomagolt three.js-szel (`roomFx`).
 */
import { readFileSync } from "node:fs";
import { resolve } from "node:path";
import { beforeAll, describe, expect, it, vi } from "vitest";
import { absorbSpots, covers, glowLevels, HEAT_RANGES, heatOf, onBase, shareOf, softHeat, treat, treatable } from "@/dsp/roomAbsorb";
import { clearBetween, MAX_PATHS, soundPaths } from "@/dsp/roomPaths";
import { buildRayScene, traceRaysCpu, type RayLayout } from "@/dsp/roomRays";
import { createRoomFx } from "@/views/measure/roomFx";
import { turnToFace } from "@/views/measure/ShapeRoom3d";

vi.setConfig({ testTimeout: 120000 });
const surfaces = { walls: [], wall: "plaster", floor: "planks", ceiling: "plaster" } as unknown as RayLayout["surfaces"];
const layout = (corners: { x: number; y: number }[], extra: Partial<RayLayout> = {}): RayLayout => ({
  shape: { corners, height: 2.6, slopes: [] } as unknown as RayLayout["shape"],
  surfaces,
  furniture: [],
  left: { x: 1, y: 0.8, z: 1 },
  right: { x: 3, y: 0.8, z: 1 },
  listener: { x: 2, y: 3.5, z: 1.1 },
  ...extra,
});
const BOX = [{ x: 0, y: 0 }, { x: 4, y: 0 }, { x: 4, y: 5 }, { x: 0, y: 5 }];
const length = (p: number[][]) => p.slice(1).reduce((s, q, i) => s + Math.hypot(...q.map((v, k) => v - p[i]![k]!)), 0);

describe("a hang útjai", () => {
  const scene = buildRayScene(layout(BOX));
  const paths = soundPaths(scene, [], [], HEAT_RANGES.mid);

  it("üres téglalap szobában: 2 közvetlen, laponként 1 egyszer visszavert út, a hosszuk a tükörforrásé", () => {
    expect(paths.filter((p) => p.points.length === 2)).toHaveLength(2);
    const once = paths.filter((p) => p.points.length === 3);
    expect(once).toHaveLength(12);
    const [S, L] = [[1, 0.8, 1], [2, 3.5, 1.1]];
    const floor = once.find((p) => p.points[0]![0] === 1 && Math.abs(p.points[1]![2]) < 1e-9)!;
    expect(length(floor.points)).toBeCloseTo(Math.hypot(L[0]! - S[0]!, L[1]! - S[1]!, L[2]! + S[2]!), 6);
    expect(paths.length).toBeLessThanOrEqual(MAX_PATHS);
  });

  it("minden visszaverődésnél a beesési és a visszaverődési szög egyenlő, és a pont a szoba falán van", () => {
    for (const p of paths) {
      for (let i = 1; i < p.points.length - 1; i++) {
        const [a, b, c] = [p.points[i - 1]!, p.points[i]!, p.points[i + 1]!];
        const f = scene.faces.find((q) => treatable(q) && Math.abs([0, 1, 2].reduce((s, k) => s + (b[k]! - q.o[k]!) * q.n[k]!, 0)) < 1e-6)!;
        expect(f).toBeDefined();
        const cos = (q: number[]) => [0, 1, 2].reduce((s, k) => s + (q[k]! - b[k]!) * f.n[k]!, 0) / Math.hypot(...q.map((v, k) => v - b[k]!));
        expect(cos(a)).toBeCloseTo(cos(c), 6);
      }
    }
  });

  it("L alakú szobában a sarok takarja a közvetlen hangot, és egyetlen út sem megy át a falon", () => {
    const L = [{ x: 0, y: 0 }, { x: 6, y: 0 }, { x: 6, y: 2 }, { x: 2, y: 2 }, { x: 2, y: 5 }, { x: 0, y: 5 }];
    const s = buildRayScene(layout(L, { left: { x: 5.5, y: 1, z: 1 }, right: { x: 5, y: 1.5, z: 1 }, listener: { x: 1, y: 4.5, z: 1.1 } }));
    const all = soundPaths(s, [], [], HEAT_RANGES.mid);
    expect(all.filter((p) => p.points.length === 2)).toHaveLength(0);
    expect(all.length).toBeGreaterThan(0);
    for (const p of all) {
      for (let i = 1; i < p.points.length; i++) {
        for (let k = 1; k < 50; k++) {
          const [x, y] = [0, 1].map((q) => p.points[i - 1]![q]! + ((p.points[i]![q]! - p.points[i - 1]![q]!) * k) / 50) as [number, number];
          expect(x > 2 + 1e-6 && y > 2 + 1e-6).toBe(false);
        }
      }
    }
  });

  it("a bútor takar: a szekrényen átmenő egyenes nem akadálytalan", () => {
    const s = buildRayScene(layout(BOX, { furniture: [{ kind: "wardrobe", x: 2, y: 2, turn: 0 }] as RayLayout["furniture"] }));
    expect(clearBetween(s, [2, 0.5, 1], [2, 3.5, 1])).toBe(false);
    expect(clearBetween(s, [0.2, 0.5, 1], [0.2, 3.5, 1])).toBe(true);
    expect(clearBetween(scene, [2, 0.5, 1], [2, 3.5, 1])).toBe(true);
  });
});

describe("foltok, helyek és panelek", () => {
  it("a panel annyit gyengít az úton, amennyit az anyaga elnyel; a többi úton semmit", async () => {
    const base = buildRayScene(layout(BOX));
    const heat = heatOf(base, await traceRaysCpu(base, 20000), "mid");
    const spots = absorbSpots(base, heat);
    const spot = spots[0]!;
    const panel = treat(base, spot, [0.75, 0.75, 0.75, 0.75, 0.75, 0.75]);
    expect(covers(panel, spot)).toBe(true);
    expect(spots.slice(1).some((s) => covers(panel, s))).toBe(false);
    const plain = soundPaths(base, spots, [], HEAT_RANGES.mid);
    const paths = soundPaths(base, spots, [panel], HEAT_RANGES.mid);
    expect(paths.map((p) => p.points)).toEqual(plain.map((p) => p.points));
    expect(plain.every((p) => p.weaken === 1)).toBe(true);
    const wall = base.faces[spot.face]!.surface;
    const alpha = HEAT_RANGES.mid.reduce((s, b) => s + base.alpha[wall * 8 + b]!, 0) / 2;
    const own = paths.filter((p) => p.spot === 0 && p.points.length === 3);
    expect(own.length).toBeGreaterThan(0);
    for (const p of own) expect(p.weaken).toBeCloseTo(Math.sqrt(0.25 / (1 - alpha)), 6);
    expect(paths.filter((p) => p.points.length === 2).every((p) => p.weaken === 1)).toBe(true);
  });

  it("a panellel számolt térkép a panel nélküli lapokra kerül, és a hely aránya csökken", async () => {
    // Ferde mennyezettel a panel lapja a sorszámok közé ékelődik
    const shape = { corners: BOX, height: 2.6, slopes: [{ wall: 1, low: 1.6, width: 1.2 }] } as unknown as RayLayout["shape"];
    const plain = layout(BOX, { shape });
    const base = buildRayScene(plain);
    const before = heatOf(base, await traceRaysCpu(base, 20000), "mid");
    const total = before.reduce((s, v) => s + v, 0);
    const spot = absorbSpots(base, before)[0]!;
    expect(shareOf(base, spot, before, total)).toBeCloseTo(spot.share, 6);
    const treated = buildRayScene({ ...plain, treatments: [treat(base, spot, Array(6).fill(0.95))] });
    expect(treated.patches).toBeGreaterThan(base.patches);
    const after = onBase(base, treated, heatOf(treated, await traceRaysCpu(treated, 20000), "mid"));
    // Ami a panelről verődik vissza, az is a helyhez tartozik: 95 % elnyelésnél kevés, de nem nulla
    const wall = base.faces[spot.face]!.surface;
    const alpha = HEAT_RANGES.mid.reduce((s, b) => s + base.alpha[wall * 8 + b]!, 0) / 2;
    const ratio = shareOf(base, spot, after, total) / spot.share;
    expect(ratio).toBeGreaterThan((0.05 / (1 - alpha)) * 0.7);
    expect(ratio).toBeLessThan((0.05 / (1 - alpha)) * 1.6);
    const slope = base.faces.find((f) => f.kind === "slope")!;
    const sum = (h: Float32Array) => h.subarray(slope.patch0, slope.patch0 + slope.pu * slope.pv).reduce((s, v) => s + v, 0);
    expect(sum(after) / sum(before)).toBeCloseTo(1, 0);
    const soft = softHeat(base, before);
    expect(soft.reduce((s, v) => s + v, 0) / total).toBeCloseTo(1, 4);
    const glow = glowLevels(soft, Math.max(...soft));
    expect(glow).toHaveLength(base.faces.filter(treatable).reduce((s, f) => s + f.pu * f.pv, 0));
    expect(Math.max(...glow)).toBeCloseTo(1, 6);
  });
});

describe("odafordulás", () => {
  const seen = (yaw: number, n: [number, number, number]) => Math.sin(yaw) * n[0] + Math.cos(yaw) * n[1];
  it("hátulról nézett falnál a legrövidebb úton fordul szembe; ami jól látszik, vagy a mennyezet, ahhoz nem nyúl", () => {
    for (const n of [[0, -1, 0], [0, 1, 0], [1, 0, 0], [-0.6, 0.8, 0]] as [number, number, number][]) {
      for (let yaw = -7; yaw < 7; yaw += 0.3) {
        const to = turnToFace(yaw, n);
        if (to === null) expect(seen(yaw, n)).toBeGreaterThan(0.35);
        else {
          expect(seen(to, n)).toBeGreaterThan(0.7);
          expect(Math.abs(to - yaw)).toBeLessThanOrEqual(Math.PI);
        }
      }
    }
    expect(turnToFace(1, [0, 0, -1])).toBeNull();
  });
});

describe("a mozgó látvány", () => {
  let THREE: Record<string, new () => { children: unknown[]; add(o: unknown): void }>;
  beforeAll(() => {
    const ctx = new Proxy({} as Record<string, unknown>, { get: (o, k) => (k in o ? o[k as string] : () => undefined), set: (o, k, v) => ((o[k as string] = v), true) });
    HTMLCanvasElement.prototype.getContext = (() => ctx) as unknown as HTMLCanvasElement["getContext"];
    const src = readFileSync(resolve(__dirname, "../../windows/third_party/three/three.min.js"), "utf8");
    const module = { exports: {} as typeof THREE };
    new Function("exports", "module", src)(module.exports, module);
    THREE = module.exports;
  });
  const run = (fx: ReturnType<typeof createRoomFx>, sec: number) => {
    let more = true;
    for (let t = 0; t < sec; t += 0.05) more = fx.tick(0.05).more;
    return more;
  };
  const make = (calm: boolean) => {
    const base = buildRayScene(layout(BOX));
    const scene = new THREE.Scene!();
    const fx = createRoomFx(THREE, scene, { light: false, calm });
    const faces = base.faces.filter(treatable);
    fx.faces(faces.map((face) => ({ face, ...(face.kind === "floor" ? { outline: BOX } : {}) })));
    const heat = new Float32Array(faces.reduce((s, f) => s + f.pu * f.pv, 0)).fill(0.5);
    const spot = { face: 0, u: 2, v: 1.3, at: [2, 0, 1.3] as [number, number, number], share: 0.2 };
    const panel = treat(base, spot, Array(6).fill(0.8), { kind: "fabric", cm: 5, gapCm: 5 });
    fx.heat(heat, null);
    fx.paths(soundPaths(base, [spot], [panel], HEAT_RANGES.mid));
    const root = scene.children[0] as { children: { children: { visible: boolean; children: { position: { z: number } }[]; material: { uniforms: Record<string, { value: number }> } }[] }[] };
    const [heats, panels] = [root.children[0]!, root.children[1]!];
    return { fx, scene, heat, panel, panels, uniform: (k: string) => heats.children[0]!.material.uniforms[k]!.value };
  };

  it("szünetben a mozgás végére ér, és utána nem rajzol tovább", () => {
    const { fx, uniform } = make(false);
    expect(run(fx, 0.2)).toBe(true);
    expect(uniform("uIgnite")).toBeLessThan(0.5);
    fx.motion(false, false);
    expect(run(fx, 3)).toBe(false);
    expect(uniform("uIgnite")).toBe(1);
    const at = uniform("uTime");
    run(fx, 1);
    expect(uniform("uTime")).toBe(at);
  });

  it("a panel becsúszik, a folt átúszik az új értékre, levételkor a panel eltűnik", () => {
    const { fx, heat, panel, panels, uniform } = make(false);
    run(fx, 2);
    fx.panels([panel]);
    expect(panels.children).toHaveLength(1);
    run(fx, 0.2);
    const early = panels.children[0]!.children[1]!.position.z;
    run(fx, 2);
    expect(panels.children[0]!.children[1]!.position.z).toBeLessThan(early);
    expect(panels.children[0]!.children[1]!.position.z).toBeCloseTo(0, 6);
    fx.heat(heat.map((v) => v / 2), heat);
    expect(uniform("uMix")).toBe(0);
    run(fx, 2);
    expect(uniform("uMix")).toBe(1);
    fx.compare(0);
    expect(uniform("uMix")).toBe(0);
    expect(panels.children[0]!.visible).toBe(false);
    fx.compare(1);
    fx.panels([]);
    run(fx, 2);
    expect(panels.children).toHaveLength(0);
  });

  it("a folt csak a panel megérkezése után kezd halványodni; a fényhullám lecseng", () => {
    const { fx, heat, panel, panels, uniform } = make(false);
    run(fx, 2);
    fx.panels([panel]);
    fx.heat(heat.map((v) => v / 2), heat);
    run(fx, 0.5);
    expect(uniform("uMix")).toBe(0);
    const wave = () => (panels.children[0]!.children[3] as unknown as { visible: boolean }).visible;
    expect(wave()).toBe(false);
    run(fx, 0.3);
    expect(wave()).toBe(true);
    expect(uniform("uMix")).toBeGreaterThan(0);
    run(fx, 2);
    expect(wave()).toBe(false);
    expect(uniform("uMix")).toBe(1);
  });

  it("csökkentett mozgásnál azonnal a végállapot látszik; elengedéskor mindent visz", () => {
    const { fx, scene, panel, panels, uniform } = make(true);
    expect(uniform("uIgnite")).toBe(1);
    fx.panels([panel]);
    expect(panels.children[0]!.children[1]!.position.z).toBeCloseTo(0, 6);
    expect(run(fx, 0.3)).toBe(false);
    fx.dispose();
    expect(scene.children).toHaveLength(0);
  });
});
