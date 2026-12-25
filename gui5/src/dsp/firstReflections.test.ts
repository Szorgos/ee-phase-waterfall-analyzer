import { describe, expect, it } from "vitest";
import { firstNullHz, panelLimitHz, panelPlan, placeDistance, strengthOf, type RoomSurface } from "@/dsp/firstReflections";
import type { RoomLayout, RoomPoint } from "@/dsp/roomModes";
import type { RoomOpening } from "@/dsp/roomOpening";

/** Kitalált, kerek méretű szoba. */
const LAYOUT: RoomLayout = {
  room: { width: 6, depth: 8, height: 3 },
  left: { x: 2, y: 1, z: 1 },
  right: { x: 4, y: 1, z: 1 },
  listener: { x: 3, y: 4, z: 1 },
};
const NORMAL: Record<RoomSurface, keyof RoomPoint> = { front: "y", back: "y", left: "x", right: "x", ceiling: "z", floor: "z" };
const AT: Record<RoomSurface, number> = { front: 0, back: 8, left: 0, right: 6, ceiling: 3, floor: 0 };
const dist = (a: RoomPoint, b: RoomPoint) => Math.hypot(a.x - b.x, a.y - b.y, a.z - b.z);
const place = (l: RoomLayout, surface: RoomSurface, o: RoomOpening[] = []) => panelPlan(l, o).places.filter((p) => p.surface === surface);

describe("első visszaverődések", () => {
  it("minden ponton a beesési és a visszaverődési szög egyenlő, egy síkban; a késés és a szint a valódi úthosszból jön", () => {
    const skew: RoomLayout = {
      room: LAYOUT.room,
      left: { x: 1.3, y: 0.4, z: 0.8 },
      right: { x: 5.1, y: 2.2, z: 1.4 },
      listener: { x: 2.7, y: 6.3, z: 1.1 },
    };
    for (const l of [LAYOUT, skew]) {
      const { reflections } = panelPlan(l);
      expect(reflections).toHaveLength(12);
      for (const r of reflections) {
        const n = NORMAL[r.surface];
        const s = l[r.speaker];
        const h = l.listener;
        const p = r.point;
        expect(p[n]).toBeCloseTo(AT[r.surface], 12);
        const inLen = dist(s, p);
        const outLen = dist(p, h);
        expect(Math.abs(s[n] - p[n]) / inLen).toBeCloseTo(r.cosAngle, 9);
        expect(Math.abs(h[n] - p[n]) / outLen).toBeCloseTo(r.cosAngle, 9);
        // a felület menti haladási irány nem törik meg
        for (const t of (["x", "y", "z"] as const).filter((k) => k !== n)) {
          expect((p[t] - s[t]) / inLen).toBeCloseTo((h[t] - p[t]) / outLen, 9);
        }
        expect(r.delayMs).toBeCloseTo(((inLen + outLen - dist(s, h)) / 343) * 1000, 9);
        expect(r.levelDb).toBeCloseTo(20 * Math.log10(dist(s, h) / (inLen + outLen)), 9);
      }
    }
  });

  it("kézzel számolt eset: elülső fal és padló", () => {
    // elülső fal: a tükörforrás y = −1; a hallgatóig 5 m-ből 1 m után metszi a falat: x = 2 + 1/5 = 2,2
    const front = place(LAYOUT, "front");
    expect(front).toHaveLength(2);
    expect(front.map((p) => p.points[0]!.along).sort()).toEqual([2.2, 3.8].map((v) => expect.closeTo(v, 9)));
    // közvetlen út √10, visszavert √26
    expect(front[0]!.levelDb).toBeCloseTo(10 * Math.log10(10 / 26), 9);
    expect(front[0]!.delayMs).toBeCloseTo(((Math.sqrt(26) - Math.sqrt(10)) / 343) * 1000, 9);
    // padló: egyforma magasságból félúton, y = 2,5 m; út √14
    const floor = place(LAYOUT, "floor");
    expect(floor).toHaveLength(2);
    expect(floor[0]!.points[0]!.point.y).toBeCloseTo(2.5, 9);
    expect(floor[0]!.levelDb).toBeCloseTo(10 * Math.log10(10 / 14), 9);
  });

  it("a helyek erősség szerint csökkennek; a sáv a pont körül ±30 cm, a fal végén megáll", () => {
    const { places } = panelPlan(LAYOUT);
    for (let i = 1; i < places.length; i++) expect(places[i]!.levelDb).toBeLessThanOrEqual(places[i - 1]!.levelDb + 1e-9);
    const front = place(LAYOUT, "front")[0]!;
    expect(front.to - front.from).toBeCloseTo(0.6, 9);
    const nearCorner = place({ ...LAYOUT, left: { x: 0.1, y: 0.2, z: 1 } }, "front").find((p) => p.points[0]!.speaker === "left")!;
    expect(nearCorner.from).toBe(0);
    expect(nearCorner.to).toBeCloseTo(nearCorner.points[0]!.along + 0.3, 9);
  });

  it("közeli pontok egy helyre kerülnek, az erősebb szintjével és a korábbi késéssel", () => {
    const close: RoomLayout = { ...LAYOUT, left: { x: 2.8, y: 1, z: 1 }, right: { x: 3.3, y: 1, z: 1 } };
    const [front, ...rest] = place(close, "front");
    expect(rest).toHaveLength(0);
    expect(front!.points).toHaveLength(2);
    expect(front!.levelDb).toBe(Math.max(...front!.points.map((p) => p.levelDb)));
    expect(front!.delayMs).toBe(Math.min(...front!.points.map((p) => p.delayMs)));
    expect(front!.from).toBeCloseTo(front!.points[0]!.along - 0.3, 9);
    expect(front!.to).toBeCloseTo(front!.points[1]!.along + 0.3, 9);
  });

  it("nyílásra nem kerül panel; a sáv a nyílás szélénél véget ér; a pont alatt véget érő nyílás nem számít", () => {
    const o = (start: number, width: number, height = 2): RoomOpening => ({ wall: "front", start, width, height });
    const hit = panelPlan(LAYOUT, [o(2, 0.5)]);
    expect(hit.reflections.filter((r) => r.inOpening).map((r) => [r.surface, r.speaker])).toEqual([["front", "left"]]);
    expect(hit.places.filter((p) => p.surface === "front").map((p) => p.points[0]!.speaker)).toEqual(["right"]);

    const beside = place(LAYOUT, "front", [o(2.3, 0.5)]).find((p) => p.points[0]!.speaker === "left")!;
    expect(beside.from).toBeCloseTo(1.9, 9);
    expect(beside.to).toBe(2.3);
    const after = place(LAYOUT, "front", [o(1.6, 0.5)]).find((p) => p.points[0]!.speaker === "left")!;
    expect(after.from).toBeCloseTo(2.1, 9);
    expect(after.to).toBeCloseTo(2.5, 9);

    // a visszaverődés 1 m magasan van, a nyílás teteje 0,8 m
    expect(place(LAYOUT, "front", [o(2, 0.5, 0.8)])).toEqual(place(LAYOUT, "front"));
  });

  it("két közeli pont közé eső nyílásnál két külön hely marad", () => {
    const close: RoomLayout = { ...LAYOUT, left: { x: 2.7, y: 1, z: 1 }, right: { x: 3.3, y: 1, z: 1 } };
    expect(place(close, "front")).toHaveLength(1);
    const split = place(close, "front", [{ wall: "front", start: 2.85, width: 0.3, height: 2 }]);
    expect(split).toHaveLength(2);
    expect(Math.min(...split.map((p) => p.to))).toBe(2.85);
    expect(Math.max(...split.map((p) => p.from))).toBeCloseTo(3.15, 9);
  });

  it("falra tolt hangfal és hallgató: nincs NaN; a felületen haladó hangból nem lesz hely", () => {
    const flat: RoomLayout = { ...LAYOUT, left: { x: 1, y: 0, z: 1 }, listener: { x: 3, y: 0, z: 1 } };
    const { places, reflections } = panelPlan(flat);
    expect(reflections.some((r) => r.surface === "front" && r.speaker === "left")).toBe(false);
    for (const r of reflections) for (const v of [r.along, r.cosAngle, r.delayMs, r.levelDb]) expect(Number.isFinite(v)).toBe(true);
    for (const p of places) expect(p.to).toBeGreaterThanOrEqual(p.from);
    const atWall = place({ ...LAYOUT, left: { x: 2, y: 0, z: 1 } }, "front").find((p) => p.points[0]!.speaker === "left")!;
    expect(atWall.levelDb).toBeCloseTo(0, 9);
    expect(firstNullHz(atWall.delayMs)).toBeNull();
  });

  it("fokozatok, első kioltás, a panel hullámhossz-határa és a távolságok", () => {
    expect([-5.9, -6, -6.1, -12, -12.1].map(strengthOf)).toEqual(["strong", "strong", "medium", "medium", "weak"]);
    expect(firstNullHz(1)).toBe(500);
    expect(panelLimitHz).toBeCloseTo(571.67, 2);
    const of = (surface: RoomSurface, speaker: string) =>
      placeDistance(LAYOUT.room, place(LAYOUT, surface).find((p) => p.points[0]!.speaker === speaker)!);
    expect(of("front", "left")).toEqual({ from: "leftCorner", cm: [220] });
    expect(of("front", "right")).toEqual({ from: "rightCorner", cm: [220] });
    expect(of("floor", "left")).toEqual({ from: "frontWall", cm: [250] });
    // bal fal: y = 1 + 3·2/(2 + 3) = 2,2 és 1 + 3·4/(4 + 3) = 2,71; a két pont egy panelre fér
    expect(of("left", "left")).toEqual({ from: "frontWall", cm: [220, 271] });
  });
});
