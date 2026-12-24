/**
 * Szobarajz, hullámtérkép (7d). A nyomásteret a független, időben léptetett hullámszámítás (`tests/roomFdtd.ts`)
 * ellenőrzi a szoba több pontján; a görbével pontonként egyeznie kell, mert ugyanarról a szobáról szólnak.
 */
import { describe, expect, it } from "vitest";
import {
  computeRoomField,
  contourSegments,
  fieldLevelAt,
  fieldStats,
  fieldVerdict,
  snapToExtremum,
  type RoomField,
  type RoomFieldInput,
} from "@/dsp/roomField";
import type { RoomPoint } from "@/dsp/roomModes";
import { computeRoomCurves, type RoomOpening } from "@/dsp/roomOpening";
import { fdtd } from "../../tests/roomFdtd";

const room = { width: 4, depth: 5, height: 2.6 };
const pt = (x: number, y: number, z: number): RoomPoint => ({ x, y, z });
const left = pt(0.45, 0.45, 0.95);
const right = pt(3.55, 0.45, 0.95);
const RIGHT: RoomOpening = { wall: "right", start: 1.6, width: 2, height: 2.6 };
const BACK: RoomOpening = { wall: "back", start: 0.4, width: 1, height: 2.1 };
const base: RoomFieldInput = { room, speakers: [left, right], z: 1.15, openings: [], t60: 0.5, freq: 60 };

function field(over: Partial<RoomFieldInput> = {}): RoomField {
  const f = computeRoomField({ ...base, ...over });
  if (!f) throw new Error("nem számolható");
  return f;
}
const SPOTS = [pt(1.75, 3.45, 1.15), pt(0.25, 4.75, 1.15), pt(2.05, 2.55, 1.15), pt(3.25, 1.95, 1.15), pt(1.05, 1.55, 1.15)];

describe("a nyomástér a görbéhez képest", () => {
  it.each<[string, RoomOpening[]]>([
    ["nyílás nélkül", []],
    ["egy nyílással", [RIGHT]],
    ["két, merőleges falon lévő nyílással", [RIGHT, BACK]],
  ])("%s: bármelyik ponton és hangfallal ugyanaz a szint", (_n, openings) => {
    for (const listener of SPOTS) {
      const r = computeRoomCurves({ room, left, right, listener }, openings, 0.5);
      if (!r.ok) throw new Error("hiba");
      for (const i of [20, 100, 160, 220, 270]) {
        const freq = r.curves.freqs[i]!;
        for (const [side, speakers] of [["left", [left]], ["right", [right]], ["both", [left, right]]] as const) {
          const want = r.curves[side][i]!;
          // Mély kioltásban a rácspontok közti becslés hibája dB-ben nagy, nyomásban nem.
          if (want < -10) continue;
          const got = fieldLevelAt(field({ speakers, openings, freq }), listener.x, listener.y);
          expect(Math.abs(got - want), `${side} ${freq.toFixed(1)} Hz (${listener.x}, ${listener.y})`).toBeLessThan(0.35);
        }
      }
    }
  });
});

describe("a nyomástér a független hullámszámításhoz képest", () => {
  it("a nyílásos szoba hat pontján és négy hangon", () => {
    const freqs = [35, 52, 70, 95];
    const spots = [...SPOTS, pt(3.75, 2.65, 1.15)];
    const ref = fdtd(room, [RIGHT], right, spots, 0.5, freqs, 0.1, 0.5);
    const diffs: number[] = [];
    freqs.forEach((freq, k) => {
      const f = field({ speakers: [right], openings: [RIGHT], freq });
      spots.forEach((p, i) => {
        const db = 20 * Math.log10(Math.hypot(ref[i]!.re[k]!, ref[i]!.im[k]!));
        if (db < -10) return;
        const d = Math.abs(fieldLevelAt(f, p.x, p.y) - db);
        diffs.push(d);
        expect(d, `${freq} Hz (${p.x}, ${p.y})`).toBeLessThan(1);
      });
    });
    expect(diffs.length).toBeGreaterThan(18);
  }, 120000);
});

describe("a nyomástér alakja", () => {
  it("a mélységi első módus hangján a szoba közepén kioltás, a két végén kiemelés van", () => {
    const f = field({ freq: 34.3 });
    const s = fieldStats(f, [left, right]);
    expect(fieldVerdict(fieldLevelAt(f, 2, 4.9) - s.mean)).toBe("boost");
    expect(fieldLevelAt(f, 2, 2.5)).toBeLessThan(fieldLevelAt(f, 2, 4.9) - 8);
  });

  it("tükrös szobában a tér is tükrös; egy oldalsó nyílással már nem", () => {
    const asym = (f: RoomField) => Math.max(...[1, 2, 3, 4].map((y) => Math.abs(fieldLevelAt(f, 0.5, y) - fieldLevelAt(f, 3.5, y))));
    expect(asym(field())).toBeLessThan(0.01);
    expect(asym(field({ openings: [RIGHT] }))).toBeGreaterThan(1);
  });

  it("az állókép fázisában a legnagyobb a látható energia", () => {
    const f = field({ openings: [RIGHT] });
    const energy = (p: number) => f.re.reduce((sum, r, i) => sum + (r * Math.cos(p) - f.im[i]! * Math.sin(p)) ** 2, 0);
    const best = energy(fieldStats(f, []).stillPhase);
    for (let i = 0; i < 24; i++) expect(energy((i * Math.PI) / 12)).toBeLessThanOrEqual(best * 1.0001);
  });

  it("az átlagba a hangfalak környezete nem számít bele; apró szobában az egész metszet számít", () => {
    const f = field();
    const all = fieldStats(f, []).mean;
    const rest = fieldStats(f, [left, right]).mean;
    expect(rest).toBeLessThan(all - 0.5);
    const tiny = field({ room: { width: 1.5, depth: 1.5, height: 2 }, speakers: [pt(0.7, 0.7, 1)] });
    expect(fieldStats(tiny, [pt(0.7, 0.7, 1)]).mean).toBe(fieldStats(tiny, []).mean);
  });

  it("200 Hz fölött, hibás szobánál, kilógó nyílásnál és helynél nincs térkép", () => {
    expect(computeRoomField({ ...base, freq: 200 })).not.toBeNull();
    expect(computeRoomField({ ...base, freq: 200.5 })).toBeNull();
    expect(computeRoomField({ ...base, room: { ...room, width: 0 } })).toBeNull();
    expect(computeRoomField({ ...base, openings: [{ ...RIGHT, start: 4 }] })).toBeNull();
    expect(computeRoomField({ ...base, speakers: [pt(5, 1, 1)] })).toBeNull();
    expect(computeRoomField({ ...base, z: Number.NaN })).toBeNull();
  });
});

describe("szintvonal és kiválasztás", () => {
  it("lejtős síkon a szintvonal a megfelelő helyen, megszakítás nélkül fut", () => {
    const v = Float32Array.from({ length: 5 * 4 }, (_, k) => Math.floor(k / 4) * 6);
    const segs = contourSegments(v, 5, 4, 9);
    expect(segs).toHaveLength(3);
    for (const [a, , c] of segs) expect([a, c]).toEqual([1.5, 1.5]);
    expect(contourSegments(v, 5, 4, 100)).toEqual([]);
  });
  it("nyeregpontnál a vonalak nem keresztezik egymást", () => {
    // Sorrend: (0,0), (0,1), (1,0), (1,1); a közép átlaga pozitív, ezért a két magas sarok összetartozik.
    const segs = contourSegments(Float32Array.of(3, -1, -1, 3), 2, 2, 0);
    expect(segs).toEqual([
      [0.75, 0, 1, 0.25],
      [0.25, 1, 0, 0.75],
    ]);
  });
  it("a kattintás a közeli csúcsra vagy gödörre ugrik, távolabb a kattintás helye marad", () => {
    const freqs = [30, 40, 50, 60, 70, 80, 90];
    const db = [0, 5, 10, 4, -3, 2, 6];
    expect(snapToExtremum(freqs, db, 51)).toBe(50);
    expect(snapToExtremum(freqs, db, 69)).toBe(70);
    expect(snapToExtremum(freqs, db, 60)).toBe(60);
    expect(snapToExtremum(freqs, db, 85)).toBe(85);
  });
});
