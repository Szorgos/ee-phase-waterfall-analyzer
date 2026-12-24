/**
 * Szobarajz, nyílás a falon (7c). A görbét egy teljesen más módszer, az időben léptetett háromdimenziós
 * hullámszámítás (`tests/roomFdtd.ts`) ellenőrzi; a többi teszt a fizikából következő azonosságokat nézi.
 */
import { describe, expect, it } from "vitest";
import { computeBassCurves, SPEED_OF_SOUND, type BassCurves, type RoomLayout, type RoomPoint } from "@/dsp/roomModes";
import { computeRoomCurves, unmirroredOpenings, validateOpenings, type RoomOpening } from "@/dsp/roomOpening";
import { fdtd } from "../../tests/roomFdtd";

declare const process: { cpuUsage(since?: { user: number; system: number }): { user: number; system: number } };

const room = { width: 4, depth: 5, height: 2.6 };
const pt = (x: number, y: number, z: number): RoomPoint => ({ x, y, z });
/** Két sarokba állított hangfal; a helyek a 0,1 m-es rács cellaközepei. */
const CORNERS: RoomLayout = { room, left: pt(0.45, 0.45, 0.95), right: pt(3.55, 0.45, 0.95), listener: pt(1.75, 3.45, 1.15) };

function curves(layout: RoomLayout, openings: RoomOpening[], draft = false): BassCurves {
  const r = computeRoomCurves(layout, openings, 0.5, draft);
  if (!r.ok) throw new Error(JSON.stringify(r.issues));
  return r.curves;
}
const maxDiff = (a: Float64Array, b: Float64Array, floor = -10) =>
  Math.max(...Array.from(a, (v, i) => (b[i]! > floor ? Math.abs(v - b[i]!) : 0)));

describe("a nyílásos görbe a független hullámszámításhoz képest", () => {
  it.each<[string, RoomOpening[]]>([
    ["jobb oldalon 2 m, teljes magasságban", [{ wall: "right", start: 1.6, width: 2, height: 2.6 }]],
    ["ajtó méretű a hátsó falon", [{ wall: "back", start: 0.4, width: 1, height: 2.1 }]],
    [
      "két, a sarokban összeérő nyílás egymásra merőleges falakon",
      [
        { wall: "right", start: 3, width: 2, height: 2 },
        { wall: "back", start: 2.4, width: 1.6, height: 2.6 },
      ],
    ],
  ])(
    "%s",
    (_name, openings) => {
      const c = curves(CORNERS, openings);
      const idx = Array.from({ length: 34 }, (_, i) => i * 10).filter((i) => c.freqs[i]! <= 200);
      const ref = fdtd(room, openings, CORNERS.right, [CORNERS.listener], 0.5, idx.map((i) => c.freqs[i]!), 0.1, 0.5)[0]!;
      const diffs: Array<{ f: number; d: number }> = [];
      idx.forEach((i, k) => {
        const db = 20 * Math.log10(Math.hypot(ref.re[k]!, ref.im[k]!));
        if (db > -10) diffs.push({ f: c.freqs[i]!, d: Math.abs(c.right[i]! - db) });
      });
      expect(diffs.length).toBeGreaterThan(20);
      for (const { f, d } of diffs) if (f <= 100) expect(d, `${f.toFixed(1)} Hz`).toBeLessThan(0.8);
      // 100 Hz fölött a 0,1 m-es rács saját hibája is nő, ezért ott a középérték számít.
      const sorted = diffs.map((x) => x.d).sort((a, b) => a - b);
      expect(sorted[sorted.length >> 1]!).toBeLessThan(0.25);
    },
    120000
  );
});

describe("a fizikából következő azonosságok", () => {
  const RIGHT: RoomOpening = { wall: "right", start: 1.6, width: 2, height: 2.6 };

  it("nyílás nélkül pontosan a merev szoba görbéje", () => {
    const rigid = computeBassCurves(CORNERS);
    if (!rigid.ok) throw new Error("hiba");
    expect(curves(CORNERS, [])).toEqual(rigid.curves);
  });

  it("a teljes falnyi nyílás elviszi a rá merőleges módust", () => {
    // A mélység és a magasság közepén a páratlan módusok nem szólnak: 43 Hz-en csak a szélességi első módus marad.
    const l: RoomLayout = { room, left: pt(0.2, 2.5, 1.3), right: pt(1.5, 0.5, 1.3), listener: pt(3.6, 2.5, 1.3) };
    const rigid = curves(l, []);
    const open = curves(l, [{ wall: "right", start: 0, width: 5, height: 2.6 }]);
    const i = rigid.freqs.findIndex((v) => v >= SPEED_OF_SOUND / 2 / room.width);
    expect(rigid.left[i]! - open.left[i]!).toBeGreaterThan(8);
  });

  it("a teljes falnyi nyílás görbéje a pontos, zárt képlettel egyezik (0,5 dB)", () => {
    const l = CORNERS;
    const got = curves(l, [{ wall: "right", start: 0, width: 5, height: 2.6 }]);
    const { width: W, depth: D, height: H } = room;
    const delta = (3 * Math.LN10) / 0.5;
    type C = [number, number];
    const mul = (a: C, b: C): C => [a[0] * b[0] - a[1] * b[1], a[0] * b[1] + a[1] * b[0]];
    const add = (a: C, b: C): C => [a[0] + b[0], a[1] + b[1]];
    const div = (a: C, b: C): C => {
      const m = b[0] ** 2 + b[1] ** 2;
      return [(a[0] * b[0] + a[1] * b[1]) / m, (a[1] * b[0] - a[0] * b[1]) / m];
    };
    const exp = (g: C, x: number): C => [Math.exp(g[0] * x) * Math.cos(g[1] * x), Math.exp(g[0] * x) * Math.sin(g[1] * x)];
    const xs = Math.min(l.right.x, l.listener.x);
    const xl = Math.max(l.right.x, l.listener.x);
    let checked = 0;
    for (let i = 0; i < got.freqs.length; i += 15) {
      const om = 2 * Math.PI * got.freqs[i]!;
      const k = om / SPEED_OF_SOUND;
      let sum: C = [0, 0];
      for (let ny = 0; ny < 60; ny++) {
        for (let nz = 0; nz < 32; nz++) {
          // γ² = ky² + kz² − k² + 2jδω/c²; a falon ∂p/∂n = −jk·p, a visszaverődés R = (γ − jk)/(γ + jk)
          const re = ((ny * Math.PI) / D) ** 2 + ((nz * Math.PI) / H) ** 2 - k * k;
          const im = (2 * delta * om) / SPEED_OF_SOUND ** 2;
          const mag = Math.hypot(re, im);
          const g: C = [Math.sqrt((mag + re) / 2), Math.sqrt((mag - re) / 2)];
          const R = div([g[0], g[1] - k], [g[0], g[1] + k]);
          // Számláló és nevező e^{−γW}-vel szorozva, hogy ne csorduljon túl
          const near = add(exp(g, xs - xl), exp(g, -xs - xl));
          const back = mul(R, add(exp(g, xs + xl - 2 * W), exp(g, -xs + xl - 2 * W)));
          const den = mul(g, add([1, 0], mul([-R[0], -R[1]], exp(g, -2 * W))));
          const psi =
            (((ny ? 2 : 1) * (nz ? 2 : 1)) / (D * H)) *
            Math.cos((ny * Math.PI * l.right.y) / D) *
            Math.cos((ny * Math.PI * l.listener.y) / D) *
            Math.cos((nz * Math.PI * l.right.z) / H) *
            Math.cos((nz * Math.PI * l.listener.z) / H);
          const v = div(add(near, back), den);
          sum = add(sum, [(v[0] * psi) / 2, (v[1] * psi) / 2]);
        }
      }
      const db = 20 * Math.log10(4 * Math.PI * Math.hypot(...sum));
      if (db < -10) continue;
      checked++;
      expect(Math.abs(got.right[i]! - db), `${got.freqs[i]!.toFixed(1)} Hz`).toBeLessThan(0.5);
    }
    expect(checked).toBeGreaterThan(15);
  });

  it("minél nagyobb a nyílás, annál kevesebb hangenergia marad a szobában", () => {
    const spots = [pt(0.8, 1.7, 1.1), pt(2.1, 2.6, 1.1), pt(3.2, 3.9, 1.1), pt(1.4, 4.6, 1.1)];
    const energy = (openings: RoomOpening[]) =>
      spots.reduce((sum, listener) => {
        const c = curves({ ...CORNERS, listener }, openings);
        return sum + c.left.reduce((s, v, i) => s + 10 ** (v / 10) * c.freqs[i]!, 0);
      }, 0);
    const all = [0, 0.5, 1, 2, 3.5, 5].map((width) => energy(width ? [{ wall: "right", start: 0, width, height: 2.6 }] : []));
    for (let i = 1; i < all.length; i++) expect(all[i]!).toBeLessThan(all[i - 1]!);
  });

  it("a hullámszámításban a hangenergia nyílással is csak csökken, és gyorsabban, mint nélküle", () => {
    const run = (o: RoomOpening[]) => fdtd(room, o, pt(3.5, 0.5, 0.9), [pt(1.7, 3.5, 1.1)], 0.5, [50], 0.2, 0.3)[0]!.energy;
    const closed = run([]);
    const open = run([{ wall: "right", start: 1.6, width: 2, height: 2.6 }]);
    for (let i = 1; i < open.length; i++) expect(open[i]!).toBeLessThan(open[i - 1]!);
    expect(open.at(-1)! / open[0]!).toBeLessThan(0.5 * (closed.at(-1)! / closed[0]!));
  });

  it("a tükrözött szoba görbéje a két hangfal cseréje", () => {
    const m = (p: RoomPoint) => ({ ...p, x: room.width - p.x });
    const mirrored: RoomLayout = { room, left: m(CORNERS.right), right: m(CORNERS.left), listener: m(CORNERS.listener) };
    const a = curves(CORNERS, [RIGHT]);
    const b = curves(mirrored, [{ ...RIGHT, wall: "left" }]);
    expect(maxDiff(b.left, a.right)).toBeLessThan(0.01);
    expect(maxDiff(b.right, a.left)).toBeLessThan(0.01);
  });

  it("a szoba elforgatása (szélesség és mélység cseréje) nem változtat: mind a négy fal ugyanúgy számol", () => {
    const swap = (p: RoomPoint) => ({ ...p, x: p.y, y: p.x });
    const turned: RoomLayout = {
      room: { width: room.depth, depth: room.width, height: room.height },
      left: swap(CORNERS.left),
      right: swap(CORNERS.right),
      listener: swap(CORNERS.listener),
    };
    const two: RoomOpening[] = [RIGHT, { wall: "front", start: 1.2, width: 1.5, height: 2 }];
    const a = curves(CORNERS, two);
    const b = curves(turned, [
      { ...RIGHT, wall: "back" },
      { ...two[1]!, wall: "left" },
    ]);
    expect(maxDiff(b.both, a.both)).toBeLessThan(0.05);
  });

  it("két egymás melletti 1 m-es nyílás ugyanaz, mint egy 2 m-es", () => {
    const one = curves(CORNERS, [RIGHT]);
    const two = curves(CORNERS, [
      { ...RIGHT, width: 1 },
      { ...RIGHT, start: 2.6, width: 1 },
    ]);
    expect(maxDiff(two.both, one.both)).toBeLessThan(0.3);
  });

  it("a húzás közbeni közelítő görbe 1,5 dB-en belül egyezik a teljessel (−10 dB fölött)", () => {
    const full = curves(CORNERS, [RIGHT]);
    const draft = curves(CORNERS, [RIGHT], true);
    expect(draft.freqs.length).toBeLessThan(full.freqs.length / 3);
    draft.freqs.forEach((f, i) => {
      const v = full.both[full.freqs.indexOf(f)]!;
      if (v > -10) expect(Math.abs(draft.both[i]! - v), `${f} Hz`).toBeLessThan(1.5);
    });
  });
});

describe("a nyílások ellenőrzése", () => {
  const o: RoomOpening = { wall: "right", start: 1, width: 2, height: 2 };
  it.each<[string, Partial<RoomOpening>]>([
    ["a fal elé lóg", { start: -0.1 }],
    ["a fal végén túl ér", { start: 3.5 }],
    ["magasabb a szobánál", { height: 2.7 }],
    ["túl keskeny", { width: 0.1 }],
    ["nem szám", { width: Number.NaN }],
  ])("%s: hiba, a görbe nem készül el", (_n, change) => {
    expect(validateOpenings(room, [{ ...o, ...change }])).toEqual([{ code: "openingOutside", index: 0 }]);
    expect(computeRoomCurves(CORNERS, [{ ...o, ...change }]).ok).toBe(false);
  });
  it("az átfedés hiba, az összeérés nem", () => {
    expect(validateOpenings(room, [o, { ...o, start: 2.5 }])).toEqual([{ code: "openingOverlap" }]);
    expect(validateOpenings(room, [o, { ...o, start: 3 }])).toEqual([]);
    expect(validateOpenings(room, [o, { ...o, wall: "left" }])).toEqual([]);
  });
  it("tükörpár: a középre tett elülső és a két egyforma oldalsó nyílás szimmetrikus", () => {
    expect(unmirroredOpenings(room, [o])).toEqual([o]);
    expect(unmirroredOpenings(room, [o, { ...o, wall: "left" }])).toEqual([]);
    expect(unmirroredOpenings(room, [{ ...o, wall: "front", start: 1 }])).toEqual([]);
    expect(unmirroredOpenings(room, [{ ...o, wall: "back", start: 0.5 }])).toHaveLength(1);
  });
});

describe("futási idő", () => {
  it("a nyílás előkészítése után a hallgató mozgatása gyors", () => {
    const cpu = (f: () => void) => {
      const start = process.cpuUsage();
      f();
      const u = process.cpuUsage(start);
      return (u.user + u.system) / 1000;
    };
    const measure = (draft: boolean, width: number) => {
      const o: RoomOpening[] = [{ wall: "right", start: 1, width, height: 2.6 }];
      const first = cpu(() => curves(CORNERS, o, draft));
      let move = Number.POSITIVE_INFINITY;
      for (let i = 0; i < 6; i++) {
        const y = 3 + i * 0.05;
        move = Math.min(move, cpu(() => curves({ ...CORNERS, listener: { ...CORNERS.listener, y } }, o, draft)));
      }
      return { first, move };
    };
    measure(true, 1.5);
    const draft = measure(true, 2);
    const full = measure(false, 2);
    const show = (m: { first: number; move: number }) => `új nyílás ${m.first.toFixed(0)} ms, hallgató mozgatása ${m.move.toFixed(1)} ms`;
    console.info(`Nyílás CPU-idő: húzás közben ${show(draft)}; teljes ${show(full)}`);
    expect(draft.move).toBeLessThan(40);
    expect(full.first).toBeLessThan(3000);
  }, 60000);
});
