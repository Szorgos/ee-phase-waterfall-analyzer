import { describe, expect, it } from "vitest";
import { armAngleForRadius, grooveRadius, REEL, reelRadii, stylusPoint, TT } from "@/analog/analogMath";
import {
  GROOVE_STEPS,
  grooveRadii,
  nabFlangePath,
  pinchCenter,
  REEL_LAYOUT,
  REEL_VIEW,
  reelTape,
  TAPE_Y,
  TT_ARM,
  TT_LAYOUT,
  TT_VIEW,
  ttArmFrame,
  ttArmLocal,
  ttRestPoint,
  VU_CLASSIC_LAYOUT,
  VU_LAYOUT,
  vuLayout,
  vuPivot,
} from "@/views/sound/analog/geometry";

const dist = (a: readonly number[], b: readonly number[]) => Math.hypot(a[0]! - b[0]!, a[1]! - b[1]!);

/** Az útvonal pontjai (M, L és A végpontjai) sorrendben. */
function pathPoints(d: string): Array<[number, number]> {
  const out: Array<[number, number]> = [];
  for (const m of d.matchAll(/([MLA])([^MLA]+)/g)) {
    const n = m[2]!.trim().split(/[\s,]+/).map(Number);
    out.push([n[n.length - 2]!, n[n.length - 1]!]);
  }
  return out;
}

const POSITIONS = [0, 0.1, 0.25, 0.5, 0.73, 0.9, 1, null] as const;

describe("G2 orsós magnó: tekercs, szalag, nyomógörgő", () => {
  it("a tekercs mindig az agy és a perem között van (minden pozícióban)", () => {
    const { HUB, FLANGE, WINDOW_IN, WINDOW_OUT } = REEL_LAYOUT;
    expect(HUB).toBeLessThan(REEL.R0);
    expect(REEL.RMAX).toBeLessThan(FLANGE);
    // a perem kivágásán át a tekercs látszik: a kivágás a mag és a teli tekercs közé esik
    expect(WINDOW_IN).toBeLessThan(REEL.R0);
    expect(WINDOW_OUT).toBeGreaterThan(REEL.R0);
    for (const p of POSITIONS) {
      const { r1, r2 } = reelRadii(p);
      for (const r of [r1, r2]) {
        expect(r, `p = ${p}`).toBeGreaterThan(HUB);
        expect(r, `p = ${p}`).toBeGreaterThanOrEqual(REEL.R0 - 1e-9);
        expect(r, `p = ${p}`).toBeLessThanOrEqual(REEL.RMAX + 1e-9);
        expect(r, `p = ${p}`).toBeLessThan(FLANGE);
      }
    }
  });

  it("a szalag érintőpontja a tekercsen van, és onnan valódi érintőként indul (minden pozícióban)", () => {
    const { C, ROLLER, ROLLER_R } = REEL_LAYOUT;
    for (const p of POSITIONS) {
      const { r1, r2 } = reelRadii(p);
      const tape = reelTape(r1, r2);
      const pts = pathPoints(tape.d);
      const [t1, t2] = tape.reelTangent;
      // az útvonal a bal tekercs érintőpontján indul és a jobbén ér véget
      expect(pts[0]).toEqual(t1);
      expect(pts[pts.length - 1]).toEqual(t2);
      // az érintőpont a tekercs körén van (a kerekítés 0,05 egység koordinátánként)
      expect(Math.abs(dist(t1, C[0]) - r1), `p = ${p} bal`).toBeLessThan(0.1);
      expect(Math.abs(dist(t2, C[1]) - r2), `p = ${p} jobb`).toBeLessThan(0.1);
      // a szomszédos pont a terelőgörgőn van
      const n1 = pts[1]!;
      const n2 = pts[pts.length - 2]!;
      expect(Math.abs(dist(n1, ROLLER[0]) - ROLLER_R)).toBeLessThan(0.1);
      expect(Math.abs(dist(n2, ROLLER[1]) - ROLLER_R)).toBeLessThan(0.1);
      // érintő: a szalagszakasz merőleges a sugárra (a tekercsnél és a görgőnél is)
      const perp = (a: readonly number[], b: readonly number[], c: readonly number[]) => {
        const ux = b[0]! - a[0]!;
        const uy = b[1]! - a[1]!;
        const rx = a[0]! - c[0]!;
        const ry = a[1]! - c[1]!;
        return Math.abs(ux * rx + uy * ry) / (Math.hypot(ux, uy) * Math.hypot(rx, ry));
      };
      expect(perp(t1, n1, C[0]), `p = ${p} bal tekercs`).toBeLessThan(0.01);
      expect(perp(n1, t1, ROLLER[0]), `p = ${p} bal görgő`).toBeLessThan(0.01);
      expect(perp(t2, n2, C[1]), `p = ${p} jobb tekercs`).toBeLessThan(0.01);
      expect(perp(n2, t2, ROLLER[1]), `p = ${p} jobb görgő`).toBeLessThan(0.01);
      // a szalag a rajzon belül marad
      for (const [x, y] of pts) {
        expect(x).toBeGreaterThan(0);
        expect(x).toBeLessThan(REEL_VIEW.W);
        expect(y).toBeGreaterThan(0);
        expect(y).toBeLessThan(REEL_VIEW.H);
      }
    }
  });

  it("a szalag a görgők és a vezetőcsapok alatt fut, a kanyarok körívek (4 ív, mind az óramutatóval ellentétes)", () => {
    const { r1, r2 } = reelRadii(0.4);
    const d = reelTape(r1, r2).d;
    const arcs = [...d.matchAll(/A([\d.]+) ([\d.]+) 0 (\d) (\d)/g)];
    expect(arcs.map((a) => Number(a[1]))).toEqual([REEL_LAYOUT.ROLLER_R, REEL_LAYOUT.GUIDE_R, REEL_LAYOUT.GUIDE_R, REEL_LAYOUT.ROLLER_R]);
    for (const a of arcs) {
      expect(a[3]).toBe("0"); // kis ív
      expect(a[4]).toBe("0"); // óramutatóval ellentétes
    }
    // a fejek alatti szakasz vízszintes, a hajtótengely alján
    expect(d).toContain(`L${REEL_LAYOUT.HEAD_START_X} ${TAPE_Y}L${REEL_LAYOUT.CAPSTAN[0]} ${TAPE_Y}`);
    expect(TAPE_Y).toBe(REEL_LAYOUT.CAPSTAN[1] + REEL_LAYOUT.CAPSTAN_R);
  });

  it("a nyomógörgő lejátszáskor a tengelyhez szorul (a szalag köztük fut), elengedve rés van", () => {
    const { CAPSTAN, CAPSTAN_R, PINCH_R, PINCH_GAP } = REEL_LAYOUT;
    const on = pinchCenter(1);
    const off = pinchCenter(0);
    expect(dist(on, CAPSTAN)).toBeCloseTo(CAPSTAN_R + PINCH_R, 6);
    expect(on[1] - PINCH_R).toBeCloseTo(TAPE_Y, 6);
    expect(dist(off, CAPSTAN) - (CAPSTAN_R + PINCH_R)).toBeCloseTo(PINCH_GAP, 6);
    // a köztes állás folytonos, és a tartományon kívül vág
    expect(pinchCenter(0.5)[1]).toBeCloseTo((on[1] + off[1]) / 2, 1);
    expect(pinchCenter(2)).toEqual(on);
    expect(pinchCenter(-1)).toEqual(off);
    expect(PINCH_R).toBe(REEL.PINCH_R);
  });

  it("G4: a perem útvonala a külső kör és a három kivágás; a kivágások a mag és a perem között, egymást nem fedik", () => {
    const { C, FLANGE, WINDOW_IN, WINDOW_OUT, WINDOW_AT, WINDOW_HALF_OUT } = REEL_LAYOUT;
    const d = nabFlangePath(...C[0]);
    const subs = d.split("M").filter(Boolean);
    expect(subs).toHaveLength(1 + WINDOW_AT.length);
    // a kivágások csúcsai a belső és a külső íven (kerekítés 0,05 egység koordinátánként)
    for (const sub of subs.slice(1)) {
      const pts = pathPoints(`M${sub}`.replace(/Z/g, ""));
      expect(pts).toHaveLength(4);
      const r = pts.map((p) => dist(p, C[0]));
      for (const x of [r[0]!, r[1]!]) expect(Math.abs(x - WINDOW_IN)).toBeLessThan(0.1);
      for (const x of [r[2]!, r[3]!]) expect(Math.abs(x - WINDOW_OUT)).toBeLessThan(0.1);
    }
    // a tekercs magja a kivágáson át látszik, a perem a kivágáson kívül tömör
    expect(WINDOW_IN).toBeLessThan(REEL.R0);
    expect(WINDOW_OUT).toBeLessThan(FLANGE);
    // három egyforma kivágás 120°-onként, és nem érnek össze
    expect(WINDOW_AT.map((a, i) => (WINDOW_AT[(i + 1) % 3]! - a + 360) % 360)).toEqual([120, 120, 120]);
    expect(2 * WINDOW_HALF_OUT).toBeLessThan(120);
    // a két orsó útvonala csak az eltolásban különbözik
    expect(nabFlangePath(...C[1]).split("M").filter(Boolean)).toHaveLength(4);
  });

  it("az orsók, a görgők és a perem nem fedik egymást, és a rajzon belül vannak", () => {
    const { C, FLANGE, ROLLER, ROLLER_R } = REEL_LAYOUT;
    expect(dist(C[0], C[1])).toBeGreaterThan(2 * FLANGE);
    for (const i of [0, 1] as const) {
      expect(dist(C[i], ROLLER[i])).toBeGreaterThan(FLANGE + ROLLER_R);
      expect(C[i][1] - FLANGE).toBeGreaterThan(0);
      expect(C[i][1] + FLANGE).toBeLessThan(REEL_VIEW.H);
    }
  });
});

describe("G2 lemezjátszó: barázdák és a kar tűje", () => {
  it("a barázdák a lemez elejétől a végéig egyenletesen, a címke és a lemez széle között", () => {
    const g = grooveRadii();
    expect(g).toHaveLength(GROOVE_STEPS + 1);
    expect(g[0]).toBe(TT.REND);
    expect(g[g.length - 1]).toBe(TT.RSTART);
    expect(g).toContain(TT.RMID);
    for (let i = 1; i < g.length; i++) {
      // (156 − 68) / 26 ≈ 3,385, egy tizedesre kerekítve 3,3–3,5
      expect(g[i]! - g[i - 1]!).toBeGreaterThan(3.2);
      expect(g[i]! - g[i - 1]!).toBeLessThan(3.6);
    }
    expect(g[0]!).toBeGreaterThan(TT_LAYOUT.LABEL);
    expect(g[g.length - 1]!).toBeLessThan(TT_LAYOUT.RECORD);
    // a track-hézagok két barázda közé esnek
    for (const b of TT_LAYOUT.BANDS) expect(Math.min(...g.map((r) => Math.abs(r - b)))).toBeGreaterThan(1);
  });

  it.each([0, 0.5, 1])("p = %s: a kar tűje a barázdán van (±1 egység), a forgásponttól karhossznyira", (p) => {
    const tip = stylusPoint(armAngleForRadius(grooveRadius(p)));
    const r = dist(tip, TT.C);
    expect(Math.abs(r - grooveRadius(p))).toBeLessThanOrEqual(1);
    expect(Math.min(...grooveRadii().map((g) => Math.abs(g - r)))).toBeLessThanOrEqual(1);
    expect(dist(tip, TT.P)).toBeCloseTo(TT.L, 6);
  });

  it("a kar minden állásban a rajzon belül marad, nyugalomban a tű és a támasz a tányéron kívül", () => {
    for (const a of [TT.REST, armAngleForRadius(TT.RSTART), armAngleForRadius(TT.REND)]) {
      const [x, y] = stylusPoint(a);
      expect(x).toBeGreaterThan(0);
      expect(x).toBeLessThan(TT_VIEW.W);
      expect(y).toBeGreaterThan(0);
      expect(y).toBeLessThan(TT_VIEW.H);
    }
    expect(dist(stylusPoint(TT.REST), TT.C)).toBeGreaterThan(TT_LAYOUT.PLATTER);
    // G5: a támasz az S-kar csövén van (korábban a karhossz 0,74-szeresén, az egyenes kar tengelyén)
    const rest = ttRestPoint();
    expect(dist(rest, TT.C)).toBeGreaterThan(TT_LAYOUT.PLATTER);
    expect(dist(rest, TT.P)).toBeGreaterThan(TT_LAYOUT.ARM_BASE);
    expect(rest[1]).toBeLessThan(TT_VIEW.H);
    // a kar alapja a tányéron és a rajzon kívül nem lóg ki
    expect(dist(TT.P, TT.C) - TT_LAYOUT.ARM_BASE).toBeGreaterThan(TT_LAYOUT.PLATTER);
    expect(TT.P[1] - TT_LAYOUT.ARM_BASE).toBeGreaterThan(0);
    expect(TT.C[1] - TT_LAYOUT.WELL).toBeGreaterThan(0);
    expect(TT.C[1] + TT_LAYOUT.WELL).toBeLessThan(TT_VIEW.H);
    // a kar forgáspontja a tányéron kívül van
    expect(dist(TT.P, TT.C)).toBeGreaterThan(TT_LAYOUT.PLATTER + 40);
    // a tányér a rajzon belül
    expect(TT.C[1] - TT_LAYOUT.PLATTER).toBeGreaterThan(0);
    expect(TT.C[1] + TT_LAYOUT.PLATTER).toBeLessThan(TT_VIEW.H);
  });

  it("G5: az S-kar átvitele a tű pontját a kar (TT.L, 0) pontjába viszi, és a cső vége a fejrészhez ér", () => {
    const { rot, scale, headRot } = ttArmFrame();
    const end = TT_ARM.WAND[TT_ARM.WAND.length - 1]!;
    const h = (TT_ARM.HEAD_DEG * Math.PI) / 180;
    const tip = ttArmLocal([end[0] - TT_ARM.TIP_Y * Math.sin(h), end[1] + TT_ARM.TIP_Y * Math.cos(h)]);
    expect(tip[0]).toBeCloseTo(TT.L, 6);
    expect(tip[1]).toBeCloseTo(0, 6);
    // a fejrész a tűtől visszafelé (a fejrész saját −y irányában) TIP_Y·scale távolságra a cső végénél kezdődik
    const hr = (headRot * Math.PI) / 180;
    const collar = [TT.L + TT_ARM.TIP_Y * scale * Math.sin(hr), -TT_ARM.TIP_Y * scale * Math.cos(hr)];
    expect(dist(collar, ttArmLocal(end))).toBeLessThan(1e-6);
    // a terv arányai: a nagyítás kb. 1 (a terv karja ~253 egység), a cső a tű iránya fölé hajlik
    expect(scale).toBeGreaterThan(1);
    expect(scale).toBeLessThan(1.1);
    expect(rot).toBeLessThan(-90);
    expect(ttArmLocal([0, 98])[1]).toBeLessThan(0);
  });
});

describe("G2 VU: forgáspont stílusonként", () => {
  it("a Tömör kártya geometriája változatlan", () => {
    expect(vuLayout("card")).toBe(VU_LAYOUT);
    expect(VU_LAYOUT).toEqual({ W: 480, H: 330, TOP: 120, R: 282, PIVOT_BELOW: 92, CX: [330, 870] });
    expect(vuPivot(0, "card")).toEqual([330, 542]);
    expect(vuPivot(1, "card")).toEqual([870, 542]);
  });

  it.each(["metal", "wood", "line"] as const)("%s: a grafikai terv arányai (360 × 198, ív 148, forgáspont 30 alatt)", (look) => {
    const l = vuLayout(look);
    expect(l).toBe(VU_CLASSIC_LAYOUT);
    expect(l.H / l.W).toBeCloseTo(198 / 360, 2);
    expect(l.R / l.W).toBeCloseTo(148 / 360, 2);
    expect(l.PIVOT_BELOW / l.H).toBeCloseTo(30 / 198, 2);
    expect(vuPivot(0, look)).toEqual([330, l.TOP + l.H + l.PIVOT_BELOW]);
    // a mérő ugyanott van, mint a kártya (a nézet nem ugrik a stílus váltásakor)
    expect(l.TOP + l.H / 2).toBeCloseTo(VU_LAYOUT.TOP + VU_LAYOUT.H / 2, 6);
  });

  it.each(["card", "metal"] as const)("%s: a skála legfelső felirata az ablakon belül, a forgáspont az ablak alatt", (look) => {
    const l = vuLayout(look);
    const [, py] = vuPivot(0, look);
    expect(py).toBeGreaterThan(l.TOP + l.H);
    expect(py - (l.R + 36)).toBeGreaterThan(l.TOP);
  });
});
