import { describe, expect, it, vi } from "vitest";
import { MATERIAL_ALPHA, type RoomSurfaces } from "@/dsp/roomFurnish";
import { SPEED_OF_SOUND, type RoomPoint } from "@/dsp/roomModes";
import { panelPlan } from "@/dsp/firstReflections";
import { airAbsorption, buildRayScene, RAY_BANDS, RAY_BIN, RAY_BINS, rayResult, traceRaysCpu, type RayLayout, type RayScene } from "@/dsp/roomRays";
import { ceilingOf, insidePlan, planOutline, rectangleShape, type RoomShape } from "@/dsp/roomShape";

// A valódi számítás terhelt gépen is beleférjen
vi.setConfig({ testTimeout: 120000 });

const B = RAY_BANDS.length;
const surfaces: RoomSurfaces = { walls: [], wall: "plaster", floor: "laminate", ceiling: "drywall" };
const BOX: RayLayout = {
  shape: rectangleShape(5, 6, 2.6),
  surfaces,
  furniture: [],
  left: { x: 1.4, y: 1, z: 1 },
  right: { x: 3.6, y: 1, z: 1 },
  listener: { x: 2.5, y: 4, z: 1.1 },
};
/** Minden felület azonos elnyelésű és szórású, a levegő nem nyel el: a képletek ezt feltételezik. */
const plain = (layout: RayLayout, alpha: number, scatter: number): RayScene => {
  const s = buildRayScene(layout);
  s.alpha.fill(alpha);
  s.scatter.fill(scatter);
  s.air.fill(0);
  return s;
};

const ODD: RoomShape = {
  corners: [
    { x: 0, y: 0.6 },
    { x: 5.4, y: 0 },
    { x: 6.2, y: 3.4 },
    { x: 4, y: 3.6 },
    { x: 3.8, y: 6.2 },
    { x: 0.4, y: 5.6 },
  ],
  height: 2.7,
  arcs: [
    { wall: 1, radius: 2.4, out: true },
    { wall: 4, radius: 4, out: false },
  ],
  slopes: [
    { wall: 5, low: 1.2, width: 1.4 },
    { wall: 2, low: 1.6, width: 0.9 },
    { wall: 1, low: 2, width: 0.6 },
  ],
};

describe("sugárkövetés", () => {
  it("a levegő elnyelése az ISO 9613-1 táblázatához közeli (20 °C, 50 %)", () => {
    // Közölt értékek dB/km-ben: 1 kHz 4,66; 4 kHz 29,7; 8 kHz 105
    for (const [f, db] of [
      [1000, 4.66],
      [4000, 29.7],
      [8000, 105],
    ] as const) {
      expect((airAbsorption(f) * 10000) / Math.LN10 / db).toBeCloseTo(1, 1);
    }
  });

  it("a közvetlen és az első visszavert hang energiája és ideje a tükörforrásokkal egyezik", async () => {
    // Csak a bal hangfalat vizsgáljuk; a jobb a szoba túlsó sarkába kerül. Fekete padló, tükröző falak.
    const scene = plain(BOX, 0.3, 0);
    const s = scene.sources[0];
    scene.sources[1] = s;
    const l = scene.listener;
    const run = await traceRaysCpu(scene, 200000);
    expect(run.lost).toBeLessThan(5);
    const images: { d: number; order: number }[] = [];
    const R = { x: 5, y: 6, z: 2.6 };
    for (let i = -2; i <= 2; i++)
      for (let j = -2; j <= 2; j++)
        for (let k = -2; k <= 2; k++)
          for (const [p, q, r] of [0, 1].flatMap((a) => [0, 1].flatMap((b) => [0, 1].map((c) => [a, b, c] as const)))) {
            const x = 2 * i * R.x + (p ? -s.x : s.x);
            const y = 2 * j * R.y + (q ? -s.y : s.y);
            const z = 2 * k * R.z + (r ? -s.z : s.z);
            images.push({ d: Math.hypot(x - l.x, y - l.y, z - l.z), order: Math.abs(2 * i - p) + Math.abs(2 * j - q) + Math.abs(2 * k - r) });
          }
    // Az energia halmozott összege az idő függvényében, 25 ms-ig
    for (const ms of [10, 14, 18, 22, 26]) {
      const n = Math.round(ms / 1000 / RAY_BIN);
      const want = images.filter((m) => m.d / SPEED_OF_SOUND < n * RAY_BIN).reduce((e, m) => e + 0.7 ** m.order / (4 * Math.PI * m.d ** 2), 0);
      let got = 0;
      for (let t = 0; t < n; t++) got += run.hist[t * B + 3]! / 2; // két egybeeső hangfal
      expect(Math.abs(10 * Math.log10(got / want))).toBeLessThan(0.35);
    }
  });

  it("szórt visszaverődésnél a lecsengés az Eyring-képlettel egyezik", async () => {
    for (const a of [0.1, 0.3]) {
      const scene = plain(BOX, a, 1);
      const r = rayResult(scene, await traceRaysCpu(scene, 20000));
      const S = 2 * (5 * 6 + 5 * 2.6 + 6 * 2.6);
      const want = (0.161 * 5 * 6 * 2.6) / (-S * Math.log(1 - a));
      expect(Math.abs(r.decay[3]! / want - 1)).toBeLessThan(0.08);
    }
  });

  it("a foltok ott vannak, ahová a téglalap szoba panelszámítása teszi az első visszaverődést", async () => {
    const scene = plain(BOX, 0.3, 0);
    const run = await traceRaysCpu(scene, 200000);
    const plan = panelPlan({ room: { width: 5, depth: 6, height: 2.6 }, left: BOX.left, right: BOX.right, listener: BOX.listener });
    for (const [wall, name, along] of [
      [0, "front", "x"],
      [1, "right", "y"],
      [3, "left", "y"],
    ] as const) {
      const f = scene.faces.find((q) => q.kind === "wall" && q.wall === wall)!;
      let best = -1;
      let at = 0;
      for (let p = 0; p < f.pu * f.pv; p++) {
        const v = run.map[(f.patch0 + p) * B + 3]!;
        if (v > best) [best, at] = [v, p];
      }
      const u = (((at % f.pu) + 0.5) / f.pu) * f.U;
      const hit = f.o[along === "x" ? 0 : 1] + f.u[along === "x" ? 0 : 1] * u;
      const near = plan.reflections.filter((r) => r.surface === name).map((r) => Math.abs(r.point[along] - hit));
      expect(Math.min(...near)).toBeLessThan(0.35);
    }
  });

  it("szabálytalan, íves, ferde mennyezetű szoba: a sugarak bent maradnak, és a lapok a mennyezettel egyeznek", async () => {
    const at = (x: number, y: number, z: number): RoomPoint => ({ x, y, z });
    const layout: RayLayout = {
      shape: ODD,
      surfaces: { ...surfaces, walls: [undefined, "brick"] },
      furniture: [
        { kind: "sofa", x: 2.6, y: 4.2, turn: 170 },
        { kind: "rug", x: 2.6, y: 2.4, turn: 10 },
        { kind: "shelf", x: 1.9, y: 5.4, turn: 195 },
      ],
      left: at(1.8, 1.1, 1),
      right: at(3.8, 0.9, 1),
      listener: at(2.6, 3.9, 1.1),
    };
    const scene = buildRayScene(layout);
    const run = await traceRaysCpu(scene, 20000);
    expect(run.lost / run.rays).toBeLessThan(0.001);
    // Függőlegesen fölfelé a legközelebbi lap éppen a mennyezet magassága
    const h = ceilingOf(ODD);
    const line = planOutline(ODD);
    let checked = 0;
    for (let x = 0.05; x < 7.2; x += 0.23) {
      for (let y = 0.05; y < 6.2; y += 0.21) {
        if (!insidePlan(line, x, y)) continue;
        let t = Infinity;
        for (const f of scene.faces) {
          if (f.n[2] > -1e-9) continue;
          const s = ((f.o[0] - x) * f.n[0] + (f.o[1] - y) * f.n[1] + f.o[2] * f.n[2]) / f.n[2];
          const p = [x - f.o[0], y - f.o[1], s - f.o[2]];
          const a = p[0]! * f.u[0] + p[1]! * f.u[1] + p[2]! * f.u[2];
          const q = p[0]! * f.v[0] + p[1]! * f.v[1] + p[2]! * f.v[2];
          if (s > 0 && a >= 0 && a <= f.U && q >= 0 && q <= f.V) t = Math.min(t, s);
        }
        expect(t).toBeCloseTo(h(x, y), 6);
        checked++;
      }
    }
    expect(checked).toBeGreaterThan(400);
    const r = rayResult(scene, run);
    expect(r.decay.every((v) => v !== null && v > 0.1 && v < 2.5)).toBe(true);
  });

  it("a bútor és a szőnyeg rövidíti a lecsengést, a magas hangokon jobban", async () => {
    const empty = buildRayScene(BOX);
    const full = buildRayScene({
      ...BOX,
      furniture: [
        { kind: "rug", x: 2.5, y: 2.6, turn: 0, width: 3 },
        { kind: "sofa", x: 2.5, y: 4.4, turn: 180 },
        { kind: "curtain", x: 2.5, y: 0.1, turn: 0, width: 3 },
      ],
    });
    const a = rayResult(empty, await traceRaysCpu(empty, 8000)).decay;
    const b = rayResult(full, await traceRaysCpu(full, 8000)).decay;
    expect(b[5]! / a[5]!).toBeLessThan(0.75);
    expect(b[5]! / a[5]!).toBeLessThan(b[0]! / a[0]!);
    expect(MATERIAL_ALPHA.plaster[5]).toBeLessThan(0.1);
  });

  it("a hisztogram elég hosszú a zengő szobához is", () => {
    expect(RAY_BIN * RAY_BINS).toBeGreaterThan(2);
  });
});
