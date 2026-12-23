/**
 * Szobarajz (mérőterv, 7. lépés): a módusszámítás egységtesztjei. A görbét egy független módszer, a tükörforrások
 * összege ellenőrzi, nem a módusösszeg saját képlete.
 */
import { describe, expect, it } from "vitest";
import {
  clampToRoom,
  computeBassCurves,
  layoutSymmetry,
  roomModes,
  SPEED_OF_SOUND,
  validateLayout,
  type BassCurves,
  type RoomLayout,
  type RoomPoint,
  type RoomSize,
} from "@/dsp/roomModes";

/** A tesztfutó (Node) CPU-ideje; a felület típusai közt nincs benne. */
declare const process: { cpuUsage(since?: { user: number; system: number }): { user: number; system: number } };

const ROOM: RoomSize ={ width: 4.2, depth: 5.6, height: 2.65 };
const BASE: RoomLayout = {
  room: ROOM,
  left: { x: 1.1, y: 0.7, z: 0.9 },
  right: { x: 3.1, y: 0.7, z: 0.9 },
  listener: { x: 2.1, y: 3.4, z: 1.1 },
};

function curves(layout: RoomLayout, t60?: number): BassCurves {
  const r = computeBassCurves(layout, t60);
  if (!r.ok) throw new Error(JSON.stringify(r.issues));
  return r.curves;
}

function nearest(freqs: Float64Array, f: number): number {
  let best = 0;
  freqs.forEach((v, i) => {
    if (Math.abs(v - f) < Math.abs(freqs[best]! - f)) best = i;
  });
  return best;
}

const withY = (l: RoomLayout, y: number): RoomLayout => ({
  ...l,
  left: { ...l.left, y },
  right: { ...l.right, y },
});

/** A mindkét hangfal szintje a tükörforrások összegéből (ugyanaz a 0 dB: egy hangfal 1 m-re, szabad térben). */
function imageSourceDb(layout: RoomLayout, freq: number, t60: number): number {
  const { room, listener } = layout;
  const delta = (3 * Math.LN10) / t60;
  const reach = SPEED_OF_SOUND * t60 * 1.2;
  const k = (2 * Math.PI * freq) / SPEED_OF_SOUND;
  const images = (s: number, size: number, at: number) => {
    const out: number[] = [];
    const m = Math.ceil(reach / (2 * size)) + 1;
    for (let i = -m; i <= m; i++) out.push(2 * i * size + s - at, 2 * i * size - s - at);
    return out;
  };
  let re = 0;
  let im = 0;
  for (const src of [layout.left, layout.right]) {
    const xs = images(src.x, room.width, listener.x);
    const ys = images(src.y, room.depth, listener.y);
    const zs = images(src.z, room.height, listener.z);
    for (const x of xs) {
      for (const y of ys) {
        const xy = x * x + y * y;
        if (xy > reach * reach) continue;
        for (const z of zs) {
          const d = Math.sqrt(xy + z * z);
          if (d > reach) continue;
          const a = Math.exp((-delta * d) / SPEED_OF_SOUND) / d;
          re += a * Math.cos(k * d);
          im -= a * Math.sin(k * d);
        }
      }
    }
  }
  return 20 * Math.log10(Math.hypot(re, im));
}

describe("roomModes – módusfrekvenciák", () => {
  it("5 × 4 × 2,5 m-es szoba: az első módusok kézzel számolt frekvenciája, sorrendje és fajtája", () => {
    const modes = roomModes({ width: 4, depth: 5, height: 2.5 }, 90);
    const got = modes.map((m) => [m.nx, m.ny, m.nz, m.freq.toFixed(2), m.kind]);
    expect(got).toEqual([
      [0, 1, 0, "34.30", "axial"],
      [1, 0, 0, "42.88", "axial"],
      [1, 1, 0, "54.91", "tangential"],
      [0, 0, 1, "68.60", "axial"],
      [0, 2, 0, "68.60", "axial"],
      [0, 1, 1, "76.70", "tangential"],
      [1, 0, 1, "80.90", "tangential"],
      [1, 2, 0, "80.90", "tangential"],
      [2, 0, 0, "85.75", "axial"],
      [1, 1, 1, "87.87", "oblique"],
    ]);
  });

  it("a határig minden módus megvan, fölötte egy sincs", () => {
    const max = 300;
    let count = 0;
    for (let x = 0; x < 20; x++)
      for (let y = 0; y < 20; y++)
        for (let z = 0; z < 20; z++) {
          const f = 171.5 * Math.sqrt((x / 4.2) ** 2 + (y / 5.6) ** 2 + (z / 2.65) ** 2);
          if (f > 0 && f <= max) count++;
        }
    const modes = roomModes(ROOM, max);
    expect(modes).toHaveLength(count);
    expect(modes.at(-1)!.freq).toBeLessThanOrEqual(max);
  });

  it("értelmetlen méretnél üres", () => {
    expect(roomModes({ ...ROOM, depth: 0 })).toEqual([]);
    expect(roomModes({ ...ROOM, width: Number.NaN })).toEqual([]);
    expect(roomModes(ROOM, Number.POSITIVE_INFINITY)).toEqual([]);
  });
});

describe("computeBassCurves – a görbe", () => {
  it("egyezik a tükörforrások független összegével (0,5 dB-en belül, mély gödrön kívül)", () => {
    const t60 = 0.3;
    const layout: RoomLayout = { ...BASE, left: { x: 0.8, y: 0.5, z: 0.7 }, listener: { x: 1.7, y: 3.9, z: 1.2 } };
    const c = curves(layout, t60);
    let checked = 0;
    for (let i = 0; i < c.freqs.length; i += 32) {
      const ref = imageSourceDb(layout, c.freqs[i]!, t60);
      if (ref < -10) continue;
      checked++;
      expect(Math.abs(c.both[i]! - ref), `${c.freqs[i]!.toFixed(1)} Hz`).toBeLessThan(0.5);
    }
    expect(checked).toBeGreaterThanOrEqual(10);
  });

  it("20–300 Hz-es, növekvő rács, végig véges értékek", () => {
    const c = curves(BASE);
    expect(c.freqs[0]).toBeCloseTo(20, 9);
    expect(c.freqs.at(-1)).toBeCloseTo(300, 9);
    for (let i = 1; i < c.freqs.length; i++) expect(c.freqs[i]!).toBeGreaterThan(c.freqs[i - 1]!);
    for (const a of [c.left, c.right, c.both]) expect(a.every(Number.isFinite)).toBe(true);
  });

  it("a hallgató mozgatására a várt helyen változik: a szoba közepén eltűnik a hosszanti első módus", () => {
    const f010 = SPEED_OF_SOUND / 2 / ROOM.depth;
    const back = curves({ ...BASE, listener: { ...BASE.listener, y: 5.4 } });
    const middle = curves({ ...BASE, listener: { ...BASE.listener, y: ROOM.depth / 2 } });
    const i = nearest(back.freqs, f010);
    expect(back.both[i]! - middle.both[i]!).toBeGreaterThan(6);
  });

  it("a húzás közbeni közelítő görbe kevesebb ponton 1 dB-en belül egyezik a teljessel (−10 dB fölött)", () => {
    const full = curves(BASE);
    const r = computeBassCurves(BASE, undefined, true);
    if (!r.ok) throw new Error("hiba");
    expect(r.curves.freqs.length).toBeLessThan(full.freqs.length / 3);
    expect(r.curves.freqs.at(-1)).toBeCloseTo(300, 9);
    r.curves.freqs.forEach((f, i) => {
      const k = full.freqs.indexOf(f);
      expect(k).toBeGreaterThanOrEqual(0);
      if (full.both[k]! > -10) expect(Math.abs(r.curves.both[i]! - full.both[k]!), `${f} Hz`).toBeLessThan(1);
    });
  });

  it("5 cm-es lépés is látszik a görbén", () => {
    const a = curves(BASE).both;
    const b = curves({ ...BASE, listener: { ...BASE.listener, y: BASE.listener.y + 0.05 } }).both;
    expect(Math.max(...a.map((v, i) => Math.abs(v - b[i]!)))).toBeGreaterThan(0.2);
  });

  it("a falhoz tett hangfal jobban gerjeszti a hosszanti első módust, és átlagosan több a mélye", () => {
    const i = nearest(curves(BASE).freqs, SPEED_OF_SOUND / 2 / ROOM.depth);
    const at = (y: number) => curves(withY({ ...BASE, listener: { ...BASE.listener, y: 5.4 } }, y)).both;
    const wall = at(0);
    const quarter = at(ROOM.depth / 4);
    const half = at(ROOM.depth / 2);
    // Negyedmélységben cos(45°) ≈ −3 dB a módus gerjesztése; félmélységben nulla. A többi módus kissé eltolja.
    expect(wall[i]! - quarter[i]!).toBeGreaterThan(1.5);
    expect(wall[i]! - quarter[i]!).toBeLessThan(4.5);
    expect(wall[i]! - half[i]!).toBeGreaterThan(6);
    const lowMean = (a: Float64Array) => {
      const end = nearest(curves(BASE).freqs, 80);
      return a.slice(0, end + 1).reduce((s, v) => s + v, 0) / (end + 1);
    };
    expect(lowMean(wall)).toBeGreaterThan(lowMean(quarter) + 1);
  });

  it("a hosszabb lecsengés magasabb módus-csúcsot ad", () => {
    const l = { ...BASE, listener: { ...BASE.listener, y: 5.4 } };
    const i = nearest(curves(l).freqs, SPEED_OF_SOUND / 2 / ROOM.depth);
    expect(curves(l, 1).both[i]!).toBeGreaterThan(curves(l, 0.3).both[i]! + 3);
  });
});

describe("layoutSymmetry", () => {
  it("tükrös elrendezés: szimmetrikus, és a bal és a jobb görbe egyforma", () => {
    expect(layoutSymmetry(BASE).symmetric).toBe(true);
    const c = curves(BASE);
    c.left.forEach((v, i) => expect(v).toBeCloseTo(c.right[i]!, 6));
  });

  it.each<[string, Partial<RoomLayout>, "sides" | "depth" | "height" | "listener", number]>([
    ["a jobb hangfal közelebb a falhoz", { right: { x: 3.3, y: 0.7, z: 0.9 } }, "sides", -0.2],
    ["a jobb hangfal hátrébb", { right: { x: 3.1, y: 0.8, z: 0.9 } }, "depth", 0.1],
    ["a jobb hangfal magasabban", { right: { x: 3.1, y: 0.7, z: 1.0 } }, "height", 0.1],
    ["a hallgató balra ül", { listener: { x: 1.9, y: 3.4, z: 1.1 } }, "listener", -0.2],
  ])("%s: nem szimmetrikus, az eltérés megvan", (_n, change, key, value) => {
    const s = layoutSymmetry({ ...BASE, ...change });
    expect(s.symmetric).toBe(false);
    expect(s.offsets[key]).toBeCloseTo(value, 9);
  });

  it("2 cm eltérés még belefér, egy 5 cm-es lépés már nem", () => {
    const moved = (d: number) => layoutSymmetry({ ...BASE, listener: { ...BASE.listener, x: 2.1 + d } }).symmetric;
    expect(moved(0.02)).toBe(true);
    expect(moved(0.05)).toBe(false);
  });
});

describe("bemenet-ellenőrzés", () => {
  it.each([0, -3, 0.5, 40, Number.NaN, Number.POSITIVE_INFINITY])("hibás szélesség: %s", (width) => {
    const r = computeBassCurves({ ...BASE, room: { ...ROOM, width } });
    expect(r).toEqual({ ok: false, issues: [{ code: "size", field: "width", min: 1.5, max: 12 }] });
  });

  it.each<["left" | "right" | "listener", keyof RoomPoint, number, number]>([
    ["left", "x", -0.01, 4.2],
    ["right", "y", 5.61, 5.6],
    ["listener", "z", 2.7, 2.65],
    ["listener", "x", Number.NaN, 4.2],
  ])("falon kívüli hely: %s %s = %s", (place, axis, value, max) => {
    const layout = { ...BASE, [place]: { ...BASE[place], [axis]: value } };
    expect(validateLayout(layout)).toEqual([{ code: "outside", place, axis, max }]);
    expect(computeBassCurves(layout).ok).toBe(false);
  });

  it("a falhoz érő hely érvényes", () => {
    expect(validateLayout({ ...BASE, left: { x: 0, y: 0, z: 0 }, right: { x: 4.2, y: 0, z: 0 } })).toEqual([]);
  });

  it("a hangfalra ültetett hallgató és a lehetetlen lecsengés hiba", () => {
    expect(validateLayout({ ...BASE, listener: { x: 1.2, y: 0.8, z: 1.0 } })).toEqual([
      { code: "tooClose", place: "left", min: 0.5 },
    ]);
    expect(validateLayout(BASE, 0)).toEqual([{ code: "t60", min: 0.1, max: 3 }]);
  });

  it("clampToRoom a kicsinyített szobába húzza vissza a helyet", () => {
    const p = clampToRoom({ ...ROOM, width: 3 }, { x: 3.1, y: -1, z: 0.9 });
    expect(p).toEqual({ x: 3, y: 0, z: 0.9 });
  });
});

describe("futási idő", () => {
  // CPU-idő, nem falióra: más folyamat terhelése ne buktassa. A legjobb kör számít, hogy a bemelegedés se.
  const bestCpuMs = (layout: RoomLayout, rounds: number, draft = false) => {
    let best = Number.POSITIVE_INFINITY;
    for (let round = 0; round < rounds; round++) {
      const start = process.cpuUsage();
      for (let i = 0; i < 3; i++) {
        computeBassCurves({ ...layout, listener: { ...layout.listener, y: 3 + i * 0.05 } }, undefined, draft);
      }
      const used = process.cpuUsage(start);
      best = Math.min(best, (used.user + used.system) / 1000 / 3);
    }
    return best;
  };

  it("húzás közben képkockánként számolható", () => {
    const typical = bestCpuMs(BASE, 12);
    const big: RoomLayout = {
      room: { width: 12, depth: 12, height: 5 },
      left: { x: 4, y: 1.3, z: 0.9 },
      right: { x: 8.1, y: 1.3, z: 0.9 },
      listener: { x: 6.2, y: 3, z: 1.1 },
    };
    const largest = bestCpuMs(big, 3);
    const largestDraft = bestCpuMs(big, 4, true);
    console.info(`Szobarajz CPU-idő: átlagos szoba ${typical.toFixed(2)} ms, legnagyobb szoba ${largest.toFixed(2)} ms, húzás közben ${largestDraft.toFixed(2)} ms`);
    expect(typical).toBeLessThan(16);
    expect(largest).toBeLessThan(150);
    expect(largestDraft).toBeLessThan(largest / 2);
    // A tesztfutó időkorlátja falióra: terhelt gépen a fix 5 s kevés lehet.
  }, 60000);
});
