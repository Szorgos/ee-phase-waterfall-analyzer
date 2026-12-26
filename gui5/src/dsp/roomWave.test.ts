import { describe, expect, it } from "vitest";
import { computeRoomCurves } from "@/dsp/roomOpening";
import { rigidResponse, type RoomPoint, type RoomResponse } from "@/dsp/roomModes";
import {
  ceilingOf,
  insidePlan,
  planOutline,
  rectangleShape,
  shapeArea,
  validatePlaces,
  validateShape,
  wallAngle,
  type RoomShape,
} from "@/dsp/roomShape";
import { fromCelsius, speedOfSound, toCelsius } from "@/dsp/roomTemperature";
import { buildWaveGrid, planRun, pointWeights, runWaveCpu, solveAt, solveShape, transferAt } from "@/dsp/roomWave";

const db = (r: { re: Float64Array; im: Float64Array }, i: number) => 20 * Math.log10(Math.hypot(r.re[i]!, r.im[i]!));
const grid = (lo: number, hi: number, n = 60) => Float64Array.from({ length: n }, (_, i) => lo * (hi / lo) ** (i / (n - 1)));

/** Átlagos és legnagyobb eltérés dB-ben, csak ott, ahol a pontos görbe nincs mély gödörben. */
function diff(a: RoomResponse, b: RoomResponse, side: "left" | "right" = "left") {
  let sum = 0;
  let max = 0;
  let n = 0;
  for (let i = 0; i < a.freqs.length; i++) {
    const want = db(b[side], i);
    if (want < -12) continue;
    const e = Math.abs(db(a[side], i) - want);
    sum += e;
    max = Math.max(max, e);
    n++;
  }
  return { mean: sum / n, max, n };
}

/** L alakú szoba beugróval, két összeérő ferde fallal. */
const L_ROOM: RoomShape = {
  corners: [
    { x: 0, y: 0 },
    { x: 6, y: 0 },
    { x: 6, y: 3.4 },
    { x: 3.6, y: 3.4 },
    { x: 3.6, y: 5.2 },
    { x: 0, y: 5.2 },
    { x: 0, y: 4.4 },
    { x: -0.5, y: 4.4 },
    { x: -0.5, y: 3.4 },
    { x: 0, y: 3.4 },
  ],
  height: 2.7,
  slopes: [
    { wall: 0, low: 1.3, width: 1.5 },
    { wall: 1, low: 1.3, width: 1.5 },
  ],
};

describe("szoba alakja", () => {
  it("terület, belül és kívül, mindkét körüljárással", () => {
    expect(shapeArea(L_ROOM)).toBeCloseTo(6 * 3.4 + 3.6 * 1.8 + 0.5, 9);
    for (const c of [L_ROOM.corners, [...L_ROOM.corners].reverse()]) {
      expect(insidePlan(c, 5, 1)).toBe(true);
      expect(insidePlan(c, 5, 4)).toBe(false);
      expect(insidePlan(c, -0.3, 4)).toBe(true);
      expect(insidePlan(c, -0.3, 3)).toBe(false);
    }
  });

  it("ferde mennyezet: a fal mentén alacsony, két ferde sík éllel ér össze, a körüljárás iránya mindegy", () => {
    const n = L_ROOM.corners.length;
    const back: RoomShape = {
      ...L_ROOM,
      corners: [...L_ROOM.corners].reverse(),
      // megfordítva az i. fal az (n − 2 − i). lesz
      slopes: L_ROOM.slopes.map((s) => ({ ...s, wall: (n - 2 - s.wall + n) % n })),
    };
    for (const h of [ceilingOf(L_ROOM), ceilingOf(back)]) {
      expect(h(2, 0)).toBeCloseTo(1.3, 6);
      expect(h(2, 0.75)).toBeCloseTo(2, 6);
      expect(h(2, 1.5)).toBeCloseTo(2.7, 6);
      expect(h(2, 4)).toBeCloseTo(2.7, 6);
      expect(h(6, 2)).toBeCloseTo(1.3, 6);
      // az élen a két sík egyforma magas, mellette a közelebbi fal számít
      expect(h(5.25, 0.75)).toBeCloseTo(2, 6);
      expect(h(5.7, 1)).toBeCloseTo(1.3 + (0.3 / 1.5) * 1.4, 6);
      expect(h(5, 0.3)).toBeCloseTo(1.3 + (0.3 / 1.5) * 1.4, 6);
    }
  });

  it("beugró sarokban végződő falnál a ferde sík a fal végén véget ér", () => {
    // a 3,6 m-nél álló belső fal (4. fal) fölött ferde: a szoba másik szárnyára nem nyúlik át
    const s: RoomShape = { ...L_ROOM, slopes: [{ wall: 3, low: 1.5, width: 1 }] };
    const h = ceilingOf(s);
    expect(h(3.6 - 0.001, 4.5)).toBeCloseTo(1.5, 2);
    expect(h(3.5, 3)).toBeCloseTo(2.7, 6);
  });

  it("hibás alak: kevés sarok, metsző falak, rövid fal, rossz magasság, rossz ferde fal", () => {
    expect(validateShape(L_ROOM)).toEqual([]);
    expect(validateShape(rectangleShape(4, 5, 2.6))).toEqual([]);
    const bad = (s: Partial<RoomShape>) => validateShape({ ...rectangleShape(4, 5, 2.6), ...s }).map((i) => i.code);
    expect(bad({ corners: [{ x: 0, y: 0 }, { x: 4, y: 0 }] })).toEqual(["corners"]);
    expect(bad({ corners: [{ x: 0, y: 0 }, { x: 4, y: 0 }, { x: NaN, y: 2 }] })).toEqual(["corners"]);
    expect(bad({ corners: [{ x: 0, y: 0 }, { x: 4, y: 5 }, { x: 4, y: 0 }, { x: 0, y: 5 }] })).toContain("crossing");
    expect(bad({ corners: [{ x: 0, y: 0 }, { x: 4, y: 0 }, { x: 4, y: 0.05 }, { x: 4, y: 5 }, { x: 0, y: 5 }] })).toContain("wallShort");
    expect(bad({ corners: [{ x: 0, y: 0 }, { x: 14, y: 0 }, { x: 14, y: 5 }, { x: 0, y: 5 }] })).toContain("extent");
    expect(bad({ height: 1.2 })).toContain("height");
    for (const slope of [{ wall: 4, low: 1, width: 1 }, { wall: 0, low: 2.6, width: 1 }, { wall: 0, low: 1, width: 0 }]) {
      expect(bad({ slopes: [slope] })).toContain("slope");
    }
    expect(bad({ slopes: [{ wall: 0, low: 1, width: 1 }, { wall: 0, low: 1, width: 2 }] })).toContain("slope");
  });

  it("a helyek a szobán belül és a ferde mennyezet alatt lehetnek", () => {
    const ok = { left: { x: 1.5, y: 0.6, z: 1 }, right: { x: 3.5, y: 0.6, z: 1 }, listener: { x: 2.4, y: 3.6, z: 1.1 } };
    expect(validatePlaces(L_ROOM, ok)).toEqual([]);
    expect(validatePlaces(L_ROOM, { ...ok, listener: { x: 5, y: 4.5, z: 1 } })).toEqual([{ code: "place", place: "listener" }]);
    expect(validatePlaces(L_ROOM, { ...ok, left: { x: 1.5, y: 0.1, z: 1.6 } })).toEqual([{ code: "place", place: "left" }]);
    expect(validatePlaces(L_ROOM, { ...ok, listener: { x: 1.6, y: 0.7, z: 1 } }).map((i) => i.code)).toEqual(["tooClose"]);
  });
});

describe("rács", () => {
  it("a térfogat a valódi, ferde falaknál is; a csatolások kölcsönösek", () => {
    // Két ferde prizma, a sarokban közös résszel: a hiányzó térfogat zárt képlettel
    const full = shapeArea(L_ROOM) * 2.7;
    const wedge = (len: number) => (len * 1.5 * 1.4) / 2;
    const corner = (1.4 * 1.5 * 1.5) / 3; // a két ék közös darabja (gúla)
    const want = full - wedge(6) - wedge(3.4) + corner;
    const g = buildWaveGrid(L_ROOM, 0.12);
    const got = g.volume.reduce((s, v) => s + v, 0);
    expect(Math.abs(got / want - 1)).toBeLessThan(0.01);
    const off = [-1, 1, -g.nx, g.nx, -g.nx * g.ny, g.nx * g.ny];
    let open = 0;
    let wrong = 0;
    for (let c = 0; c < g.volume.length; c++) {
      for (let f = 0; f < 6; f++) {
        const k = g.coef[c * 6 + f]!;
        if (k === 0) continue;
        open++;
        // Nyitott lap csak levegős cella felé van, és coef·V mindkét oldalról ugyanaz
        const o = c + off[f]!;
        const here = k * g.volume[c]!;
        if (!(g.volume[o]! > 0) || Math.abs(here - g.coef[o * 6 + (f ^ 1)]! * g.volume[o]!) > here * 1e-4) wrong++;
      }
    }
    expect(open).toBeGreaterThan(100000);
    expect(wrong).toBe(0);
  });

  it("téglalapnál minden cella egész, és a falak zártak", () => {
    const g = buildWaveGrid(rectangleShape(4, 5, 2.6), 0.23);
    expect(g.airCells).toBe(g.nx * g.ny * g.nz);
    const v = g.dx * g.dy * g.dz;
    for (const x of g.volume) expect(x).toBeCloseTo(v, 6);
    expect(g.volume.reduce((s, x) => s + x, 0)).toBeCloseTo(52, 3);
    expect(g.coef[0]).toBe(0); // bal elülső alsó sarok: x−, y−, z− zárt
    expect(g.coef[2]).toBe(0);
    expect(g.coef[4]).toBe(0);
  });

  it("a pont súlyai 1-re egészülnek ki, a fal melletti pont sem kerül falba", () => {
    const g = buildWaveGrid(L_ROOM, 0.15);
    for (const p of [{ x: 0.01, y: 3.0, z: 0.01 }, { x: 5.99, y: 0.02, z: 0.6 }, { x: 2, y: 2, z: 1.3 }]) {
      const w = pointWeights(g, p);
      expect(w.reduce((s, c) => s + c.weight, 0)).toBeCloseTo(1, 9);
      for (const c of w) expect(g.volume[c.cell]!).toBeGreaterThan(0);
    }
  });
});

describe("hullámszámítás", () => {
  const t60 = 0.5;

  it("téglalap alakú szobában egyezik a módusösszeg képletével (20–200 Hz)", async () => {
    const at = { left: { x: 0.9, y: 0.6, z: 0.9 }, right: { x: 3.2, y: 0.7, z: 0.9 }, listener: { x: 1.8, y: 3.4, z: 1.2 } };
    const exact = rigidResponse({ room: { width: 4, depth: 5, height: 2.6 }, ...at }, t60, false);
    const keep = Array.from(exact.freqs.keys()).filter((i) => exact.freqs[i]! <= 200);
    const pick = (r: { re: Float64Array; im: Float64Array }) => ({
      re: Float64Array.from(keep, (i) => r.re[i]!),
      im: Float64Array.from(keep, (i) => r.im[i]!),
    });
    const want = { freqs: Float64Array.from(keep, (i) => exact.freqs[i]!), left: pick(exact.left), right: pick(exact.right) };
    const got = await solveShape({ shape: rectangleShape(4, 5, 2.6), ...at }, want.freqs, { t60, step: 0.12 });
    for (const side of ["left", "right"] as const) {
      const d = diff(got, want, side);
      expect(d.n).toBeGreaterThan(40);
      expect(d.mean).toBeLessThan(0.5);
    }
    // A fázis is stimmel: a két hangfal összege nem romlik el
    const both = (r: RoomResponse, i: number) => 20 * Math.log10(Math.hypot(r.left.re[i]! + r.right.re[i]!, r.left.im[i]! + r.right.im[i]!));
    let sum = 0;
    let n = 0;
    for (let i = 0; i < want.freqs.length; i++) {
      if (both(want, i) < -6) continue;
      sum += Math.abs(both(got, i) - both(want, i));
      n++;
    }
    expect(sum / n).toBeLessThan(0.7);
  }, 60000);

  it("elforgatott téglalap: ugyanaz a szoba 30 fokkal elfordítva ugyanazt adja", async () => {
    const a = Math.PI / 6;
    const rot = (p: { x: number; y: number }) => ({ x: p.x * Math.cos(a) - p.y * Math.sin(a), y: p.x * Math.sin(a) + p.y * Math.cos(a) });
    const base = rectangleShape(3.4, 4.2, 2.5);
    const at = { left: { x: 0.8, y: 0.6, z: 0.8 }, right: { x: 2.7, y: 0.6, z: 0.8 }, listener: { x: 1.4, y: 3, z: 1.1 } };
    const turned = {
      shape: { ...base, corners: base.corners.map(rot) },
      left: { ...rot(at.left), z: at.left.z },
      right: { ...rot(at.right), z: at.right.z },
      listener: { ...rot(at.listener), z: at.listener.z },
    };
    const f = grid(25, 120);
    const straight = await solveShape({ shape: base, ...at }, f, { t60, step: 0.12 });
    const d = diff(await solveShape(turned, f, { t60, step: 0.12 }), straight);
    expect(d.mean).toBeLessThan(0.8);
  }, 60000);

  it("L alakú, beugrós, ferde mennyezetű szoba: a durvább rács a finomabbhoz tart", async () => {
    const at = { left: { x: 1.2, y: 0.6, z: 0.8 }, right: { x: 3.4, y: 0.6, z: 0.8 }, listener: { x: 1.9, y: 3.7, z: 1.1 } };
    const f = grid(25, 120);
    const [coarse, mid, fine] = await Promise.all([0.24, 0.16, 0.1].map((step) => solveShape({ shape: L_ROOM, ...at }, f, { t60, step })));
    const far = diff(coarse!, fine!);
    const near = diff(mid!, fine!);
    expect(near.mean).toBeLessThan(0.8);
    expect(near.mean).toBeLessThan(far.mean);
  }, 120000);

  it("felcserélhető: a hallgató és a hangfal helyet cserélve ugyanazt a hangot adja", () => {
    const g = buildWaveGrid(L_ROOM, 0.2);
    const run = planRun(g, t60, 200);
    const a: RoomPoint = { x: 5.2, y: 1.1, z: 0.5 };
    const b: RoomPoint = { x: -0.25, y: 3.9, z: 2 };
    const f = grid(25, 150, 30);
    const [one] = runWaveCpu(run, pointWeights(g, a), [pointWeights(g, b)]);
    const [two] = runWaveCpu(run, pointWeights(g, b), [pointWeights(g, a)]);
    const x = transferAt(run, one!, f);
    const y = transferAt(run, two!, f);
    for (let i = 0; i < f.length; i++) {
      expect(x.re[i]!).toBeCloseTo(y.re[i]!, 3);
      expect(x.im[i]!).toBeCloseTo(y.im[i]!, 3);
    }
  }, 30000);

  it("hosszú futásnál is stabil: apró elvágott celláknál sem száll el", () => {
    // éles sarkú, majdnem lapos ferde síkok: a legkisebb cellák
    const s: RoomShape = {
      corners: [{ x: 0, y: 0 }, { x: 5, y: 0.37 }, { x: 4.6, y: 3.1 }, { x: 0.21, y: 2.9 }],
      height: 2.41,
      slopes: [0, 1, 2, 3].map((wall) => ({ wall, low: 0.13, width: 1.37 })),
    };
    expect(validateShape(s)).toEqual([]);
    const g = buildWaveGrid(s, 0.17);
    const run = planRun(g, 3, 300);
    const [t] = runWaveCpu(run, pointWeights(g, { x: 2.3, y: 1.5, z: 0.4 }), [pointWeights(g, { x: 3.1, y: 1.9, z: 0.9 })]);
    const peak = (a: number, b: number) => t!.subarray(a, b).reduce((m, v) => Math.max(m, Math.abs(v)), 0);
    const n = t!.length;
    expect(peak(0, n)).toBeLessThan(1e3);
    expect(peak(Math.floor(n * 0.9), n)).toBeLessThan(peak(0, Math.floor(n * 0.2)) * 0.2);
  }, 60000);
});

/** Négyzetbe rajzolt négy kifelé ívelő fal: pontosan kör alakú szoba. */
const round = (r: number, height: number): RoomShape => {
  const a = r * Math.SQRT2;
  return { ...rectangleShape(a, a, height), arcs: [0, 1, 2, 3].map((wall) => ({ wall, radius: r, out: true })) };
};

describe("ívelt fal", () => {
  it("négy ívből kör lesz: a területe és a határa a képlettel egyezik, mindkét körüljárással", () => {
    const s = round(2.5, 2.4);
    const c = 2.5 / Math.SQRT2;
    for (const q of [s, { ...s, corners: [...s.corners].reverse() }]) {
      expect(validateShape(q)).toEqual([]);
      expect(shapeArea(q) / (Math.PI * 2.5 ** 2)).toBeCloseTo(1, 2);
      for (const p of planOutline(q)) expect(Math.hypot(p.x - c, p.y - c)).toBeCloseTo(2.5, 6);
    }
  });

  it("a befelé ívelő fal ugyanannyit vesz el, mint amennyit a kifelé ívelő hozzátesz", () => {
    const area = (out: boolean) => shapeArea({ ...rectangleShape(4, 5, 2.5), arcs: [{ wall: 0, radius: 2.6, out }] });
    const half = Math.asin(2 / 2.6);
    const segment = 2.6 ** 2 * (half - Math.sin(half) * Math.cos(half));
    expect(area(true) - 20).toBeCloseTo(segment, 1);
    expect(20 - area(false)).toBeCloseTo(segment, 1);
  });

  it("a szemközti falig érő befelé ívelő fal hiba", () => {
    const s: RoomShape = { ...rectangleShape(5, 2, 2.5), arcs: [{ wall: 0, radius: 2.5, out: false }] };
    expect(validateShape(s).map((i) => i.code)).toContain("crossing");
    expect(validateShape({ ...s, arcs: [{ wall: 7, radius: 3, out: true }] })).toEqual([{ code: "arc", wall: 7 }]);
  });

  it("belső szög: derékszög, tompaszög és beugró sarok", () => {
    expect(wallAngle(rectangleShape(4, 5, 2.5).corners, 0)).toBeCloseTo(90, 6);
    expect(wallAngle([...rectangleShape(4, 5, 2.5).corners].reverse(), 1)).toBeCloseTo(90, 6);
    expect(wallAngle(L_ROOM.corners, 2)).toBeCloseTo(270, 6);
  });

  it("kör alakú szoba: a rezonanciák a Bessel-függvényből ismert helyen vannak", async () => {
    const r = 2.5;
    const c = r / Math.SQRT2;
    // Félmagasságban a legalsó függőleges rezonancia nem szól
    const at = (deg: number, d: number) => ({ x: c + d * Math.cos((deg * Math.PI) / 180), y: c + d * Math.sin((deg * Math.PI) / 180), z: 1.2 });
    const freqs = Float64Array.from({ length: 141 }, (_, i) => 30 + i * 0.4);
    const got = await solveShape({ shape: round(r, 2.4), left: at(10, 2.2), right: at(120, 2.2), listener: at(185, 2.2) }, freqs, { t60: 2, step: 0.1, backend: async (...a) => runWaveCpu(...a) });
    const level = Array.from(freqs, (_, i) => db({ re: got.left.re, im: got.left.im }, i));
    for (const root of [1.8412, 3.0542]) {
      const want = (root * 343) / (2 * Math.PI * r);
      const near = level.map((v, i) => [v, freqs[i]!] as const).filter(([, f]) => Math.abs(f - want) < 6);
      const peak = near.reduce((m, q) => (q[0] > m[0] ? q : m));
      expect(Math.abs(peak[1] / want - 1)).toBeLessThan(0.015);
    }
  }, 60000);
});

describe("átjáró a falon", () => {
  const t60 = 0.5;
  const at = { left: { x: 0.9, y: 0.6, z: 0.9 }, right: { x: 3.2, y: 0.7, z: 0.9 }, listener: { x: 1.8, y: 3.4, z: 1.2 } };
  const room = { width: 4, depth: 5, height: 2.6 };

  it("a téglalap szoba külön megoldásával egyezik, egy és két átjáróval", async () => {
    for (const two of [false, true]) {
      const ref = computeRoomCurves({ room, ...at }, [{ wall: "right", start: 1.5, width: 1.4, height: 2 }, ...(two ? [{ wall: "back", start: 0.6, width: 0.9, height: 2 } as const] : [])], t60);
      if (!ref.ok) throw new Error("hibás bemenet");
      const base = rectangleShape(4, 5, 2.6);
      // A hátsó fal a szoba jobb sarkától indul
      const openings = [{ wall: 1, start: 1.5, width: 1.4, height: 2, sill: 0, window: false }, ...(two ? [{ wall: 2, start: 4 - 0.6 - 0.9, width: 0.9, height: 2, sill: 0, window: false }] : [])];
      const keep = Array.from(ref.curves.freqs.keys()).filter((i) => ref.curves.freqs[i]! <= 200);
      const f = Float64Array.from(keep, (i) => ref.curves.freqs[i]!);
      const got = await solveShape({ shape: { ...base, openings }, ...at }, f, { t60, step: 0.12 });
      const closed = await solveShape({ shape: base, ...at }, f, { t60, step: 0.12 });
      for (const side of ["left", "right"] as const) {
        const d = { on: 0, off: 0, n: 0 };
        keep.forEach((i, k) => {
          const want = ref.curves[side][i]!;
          if (want < -12) return;
          d.on += Math.abs(db(got[side], k) - want);
          d.off += Math.abs(db(closed[side], k) - want);
          d.n++;
        });
        expect(d.on / d.n).toBeLessThan(0.7);
        // A zárt szoba ettől jól láthatóan különbözik, tehát tényleg az átjáró hat
        expect(d.off / d.n).toBeGreaterThan(1.5);
      }
    }
  }, 120000);

  it("a veszteség a nyílás területével arányos, ferde falon is; az ablak nem nyit", () => {
    const sum = (shape: RoomShape) => {
      const g = buildWaveGrid(shape, 0.12);
      return g.loss.reduce((s, v, c) => s + v * g.volume[c]!, 0) / ((343 * g.dt) / 2);
    };
    const o = { wall: 1, start: 1, width: 1.5, height: 2, sill: 0, window: false };
    expect(sum({ ...rectangleShape(4, 5, 2.6), openings: [o] })).toBeCloseTo(3, 3);
    expect(sum({ ...L_ROOM, slopes: [], corners: L_ROOM.corners.map((p) => ({ x: p.x * 0.9 - p.y * 0.3, y: p.x * 0.3 + p.y * 0.9 })), openings: [o] })).toBeCloseTo(3, 3);
    expect(sum({ ...rectangleShape(4, 5, 2.6), openings: [{ ...o, window: true }] })).toBe(0);
  });
});

describe("hőmérséklet", () => {
  it("átváltás és hangsebesség", () => {
    expect(speedOfSound(20)).toBeCloseTo(343.2, 1);
    expect(fromCelsius(20, "F")).toBeCloseTo(68, 9);
    expect(toCelsius(293.15, "K")).toBeCloseTo(20, 9);
    for (const u of ["C", "F", "K"] as const) expect(toCelsius(fromCelsius(23.4, u), u)).toBeCloseTo(23.4, 9);
  });
  it("melegben a rezonancia a hang sebességével arányosan feljebb kerül", async () => {
    // 5 m hosszú szoba első rezonanciája: c / 10
    const layout = { shape: rectangleShape(3, 5, 2.4), left: { x: 1.4, y: 0.4, z: 1 }, right: { x: 1.6, y: 0.4, z: 1 }, listener: { x: 1.5, y: 4.6, z: 1 } };
    const f = Float64Array.from({ length: 101 }, (_, i) => 30 + i * 0.1);
    for (const c of [5, 35]) {
      const r = await solveAt(layout, f, c, { t60: 2, step: 0.2 });
      let best = 0;
      for (let i = 1; i < f.length; i++) if (db(r.left, i) > db(r.left, best)) best = i;
      expect(Math.abs(f[best]! / (speedOfSound(c) / 10) - 1)).toBeLessThan(0.006);
    }
  }, 60000);
});
