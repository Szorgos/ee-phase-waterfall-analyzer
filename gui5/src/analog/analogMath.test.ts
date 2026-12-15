import { describe, expect, it } from "vitest";
import {
  armAngleForRadius,
  armTargetAngle,
  CLIP_DB,
  dbToCompactFraction,
  dbToLedCount,
  dbToLedIndex,
  formatClock,
  grooveRadius,
  LED_COUNT,
  LED_THRESHOLDS,
  ledZoneOf,
  needleAngleDeg,
  needleResting,
  PINCH_TAU_S,
  progressOf,
  reelOmega,
  reelRadii,
  REEL,
  stepArm,
  stepNeedle,
  stepPinch,
  stepSpin,
  stylusPoint,
  TT,
  DEFAULT_VU_REF_DBFS,
  formatVuRef,
  isVuRef,
  VU_REF_OPTIONS,
  vuFraction,
  vuToFraction,
  type NeedleState,
} from "./analogMath";

/** Lépésválasz 0-ról `target`-re adott képkocka-ütemmel; visszaadja a 99 %-os időt (ms) és a túllendülést. */
function stepResponse(dtS: number, target = 0.708, reducedMotion = false) {
  let s: NeedleState = { x: 0, v: 0 };
  let t = 0;
  let t99: number | null = null;
  let maxX = 0;
  while (t < 2) {
    s = stepNeedle(s, target, dtS, reducedMotion);
    t += dtS;
    maxX = Math.max(maxX, s.x);
    if (t99 === null && s.x >= 0.99 * target) t99 = t * 1000;
  }
  return { t99, overshootPct: ((maxX - target) / target) * 100, final: s };
}

describe("VU-tű: lépésválasz (99 % 280–330 ms között)", () => {
  it.each([
    ["1 ms", 0.001],
    ["60 kocka/s", 1 / 60],
    ["144 kocka/s", 1 / 144],
    // 30 kocka/s-nál a mozgás ugyanaz (lásd a képkocka-függetlenségi tesztet), csak a 33 ms-os mintavétel
    // rácsán látszik később az átlépés, ezért itt nem szerepel.
  ])("%s ütemnél", (_label, dt) => {
    const r = stepResponse(dt);
    expect(r.t99).not.toBeNull();
    expect(r.t99!).toBeGreaterThanOrEqual(280);
    expect(r.t99!).toBeLessThanOrEqual(330);
    // ζ = 0,81: kb. 1,3 % túllendülés, a makettel egyezően
    expect(r.overshootPct).toBeGreaterThan(0.8);
    expect(r.overshootPct).toBeLessThan(2);
    expect(Math.abs(r.final.x - 0.708)).toBeLessThan(1e-4);
  });

  it("a mozgás nem függ a képkocka-ütemtől (pontos állapotátmenet)", () => {
    let a: NeedleState = { x: 0, v: 0 };
    let b: NeedleState = { x: 0, v: 0 };
    for (let i = 0; i < 12; i++) a = stepNeedle(a, 1, 1 / 60);
    for (let i = 0; i < 24; i++) b = stepNeedle(b, 1, 1 / 120);
    expect(Math.abs(a.x - b.x)).toBeLessThan(1e-9);
    expect(Math.abs(a.v - b.v)).toBeLessThan(1e-9);
  });

  it("visszaesés csendre: 300 ms után a tű a nyugalmi helyzet közelében van", () => {
    let s: NeedleState = { x: 0.708, v: 0 };
    let t = 0;
    while (t < 0.3) {
      s = stepNeedle(s, vuFraction(-120), 1 / 60);
      t += 1 / 60;
    }
    expect(s.x).toBeLessThan(0.708 * 0.02);
    for (let i = 0; i < 120; i++) s = stepNeedle(s, vuFraction(-120), 1 / 60);
    expect(needleResting(s)).toBe(true);
  });

  it("kevesebb mozgásnál nincs túllendülés", () => {
    const r = stepResponse(1 / 60, 0.708, true);
    expect(r.overshootPct).toBeLessThanOrEqual(0);
    expect(r.final.v).toBe(0);
  });

  it("az ütközők: a tű nem megy −0,02 alá és 1,08 fölé", () => {
    let s: NeedleState = { x: 0, v: 50 };
    s = stepNeedle(s, 1.06, 0.05);
    expect(s.x).toBeLessThanOrEqual(1.08);
    let d: NeedleState = { x: 0.1, v: -50 };
    d = stepNeedle(d, 0, 0.05);
    expect(d.x).toBeGreaterThanOrEqual(-0.02);
  });
});

describe("VU-skála: választható referencia (0 VU = −18 / −14 / −12 dBFS RMS), alap −14", () => {
  it("a választható értékek és az alapérték", () => {
    expect([...VU_REF_OPTIONS]).toEqual([-18, -14, -12]);
    expect(DEFAULT_VU_REF_DBFS).toBe(-14);
    expect(isVuRef(-14)).toBe(true);
    expect(isVuRef(-9)).toBe(false);
    expect(isVuRef("-14")).toBe(false);
    expect(formatVuRef(-14)).toBe("−14");
  });
  it("−18-as referencia: −18 dBFS a skála kb. 71 %-ánál, −15 dBFS (+3 VU) a végén", () => {
    expect(vuFraction(-18, -18)).toBeCloseTo(0.7079, 3);
    expect(vuFraction(-15, -18)).toBeCloseTo(1, 6);
    expect(vuFraction(-38, -18)).toBeCloseTo(0.0708, 3); // −20 VU
  });
  it("−14-es referencia (alap): −14 dBFS = 0 VU, −11 dBFS = +3 VU, −34 dBFS = −20 VU", () => {
    expect(vuFraction(-14)).toBeCloseTo(0.7079, 3);
    expect(vuFraction(-14, -14)).toBeCloseTo(0.7079, 3);
    expect(vuFraction(-11)).toBeCloseTo(1, 6);
    expect(vuFraction(-34)).toBeCloseTo(0.0708, 3);
    // a −15 dBFS RMS, ami −18-nál a skála vége volt, −14-nél −1 VU: már nem a piros mezőben
    expect(vuFraction(-15)).toBeLessThan(vuToFraction(0));
  });
  it("−12-es referencia: −12 dBFS = 0 VU, −9 dBFS = +3 VU", () => {
    expect(vuFraction(-12, -12)).toBeCloseTo(0.7079, 3);
    expect(vuFraction(-9, -12)).toBeCloseTo(1, 6);
  });
  it("csend (−120) gyakorlatilag 0, túlvezérlés legfeljebb 1,06", () => {
    expect(vuFraction(-120)).toBeLessThan(1e-4);
    expect(vuFraction(0)).toBe(1.06);
  });
  it("a tű szöge −42° … +42°", () => {
    expect(needleAngleDeg(0)).toBe(-42);
    expect(needleAngleDeg(1)).toBe(42);
    expect(needleAngleDeg(0.5)).toBe(0);
  });
});

describe("szalagtekercs: sugár a pozícióból (területmegmaradás)", () => {
  it("elején a bal tekercs teli, a jobb üres; a végén fordítva", () => {
    expect(reelRadii(0)).toEqual({ r1: REEL.RMAX, r2: REEL.R0 });
    const end = reelRadii(1);
    expect(end.r1).toBeCloseTo(REEL.R0, 9);
    expect(end.r2).toBeCloseTo(REEL.RMAX, 9);
  });

  it.each([0, 0.1, 0.25, 0.5, 0.73, 1])("p = %s: a szalag teljes területe állandó", (p) => {
    const { r1, r2 } = reelRadii(p);
    const tapeArea = r1 * r1 - REEL.R0 * REEL.R0 + (r2 * r2 - REEL.R0 * REEL.R0);
    expect(tapeArea).toBeCloseTo(REEL.RMAX * REEL.RMAX - REEL.R0 * REEL.R0, 6);
    // a jobb tekercsre átment terület a pozícióval arányos
    expect((r2 * r2 - REEL.R0 * REEL.R0) / (REEL.RMAX * REEL.RMAX - REEL.R0 * REEL.R0)).toBeCloseTo(p, 9);
  });

  it("ismert pozíciókra (G2: a 960×388-as rajz egységeiben, R0 = 61, RMAX = 132)", () => {
    expect(reelRadii(0.5).r1).toBeCloseTo(102.82, 2);
    expect(reelRadii(0.25).r1).toBeCloseTo(118.31, 2);
    expect(reelRadii(0.25).r2).toBeCloseTo(84.54, 2);
  });

  it("pozíció nélkül a két tekercs egyforma", () => {
    const { r1, r2 } = reelRadii(null);
    expect(r1).toBeCloseTo(r2, 9);
  });

  it("ω = v / r: üres magon kb. 3,4 rad/s, teli tekercsen kb. 1,6 rad/s (19 cm/s, 1,08 egység/mm)", () => {
    // a 10,5"-os orsó: a mag kb. 56,5 mm, a teli tekercs kb. 122,2 mm sugarú
    expect(REEL.R0 / REEL.UNITS_PER_MM).toBeCloseTo(56.48, 2);
    expect(REEL.RMAX / REEL.UNITS_PER_MM).toBeCloseTo(122.22, 2);
    expect(reelOmega(REEL.R0)).toBeCloseTo(3.3639, 3);
    expect(reelOmega(REEL.RMAX)).toBeCloseTo(1.5545, 3);
    expect(reelOmega(REEL.RMAX, 0)).toBe(0);
  });

  it("a görgők ugyanabból a szalagsebességből forognak: terelőgörgő kb. 588°/s, nyomógörgő kb. 759°/s", () => {
    const deg = 180 / Math.PI;
    expect(reelOmega(REEL.ROLLER_R) * deg).toBeCloseTo(587.85, 1);
    expect(reelOmega(REEL.PINCH_R) * deg).toBeCloseTo(758.52, 1);
    // a kerület mentén mindegyik ugyanazzal a sebességgel fut (v = ω · r)
    for (const r of [REEL.R0, REEL.RMAX, REEL.ROLLER_R, REEL.PINCH_R]) {
      expect((reelOmega(r) * r) / REEL.UNITS_PER_MM).toBeCloseTo(REEL.TAPE_MM_PER_S, 9);
    }
  });
});

describe("nyomógörgő: be- és kiállás", () => {
  it("50 ms-os időállandóval áll be, és pontosan eléri a célt", () => {
    expect(PINCH_TAU_S).toBe(0.05);
    expect(stepPinch(0, 1, 0.05)).toBeCloseTo(1 - Math.exp(-1), 6);
    let p = 0;
    for (let i = 0; i < 30; i++) p = stepPinch(p, 1, 1 / 60);
    expect(p).toBe(1);
    for (let i = 0; i < 30; i++) p = stepPinch(p, 0, 1 / 60);
    expect(p).toBe(0);
  });
  it("kevesebb mozgásnál azonnal a helyén; dt = 0-nál nem mozdul", () => {
    expect(stepPinch(0, 1, 1 / 60, true)).toBe(1);
    expect(stepPinch(0.3, 1, 0)).toBe(0.3);
  });
});

describe("hangkar: szög ismert pozíciókra", () => {
  const dist = (a: readonly number[], b: readonly number[]) => Math.hypot(a[0]! - b[0]!, a[1]! - b[1]!);

  it.each([
    [0, TT.RSTART],
    [0.5, (TT.RSTART + TT.REND) / 2],
    [1, TT.REND],
  ])("p = %s: a tű a tányér középpontjától a várt sugáron van", (p, r) => {
    expect(grooveRadius(p)).toBeCloseTo(r, 9);
    const tip = stylusPoint(armAngleForRadius(grooveRadius(p)));
    expect(dist(tip, TT.C)).toBeCloseTo(r, 6);
    expect(dist(tip, TT.P)).toBeCloseTo(TT.L, 6);
  });

  it("ismert szögek (fok)", () => {
    // G2 elrendezés (760×408): lemez eleje ~124,3°, közepe ~134,7°, vége ~145,0° (nyugalom: 100°)
    expect(armAngleForRadius(TT.RSTART)).toBeCloseTo(124.29, 1);
    expect(armAngleForRadius(TT.RMID)).toBeCloseTo(134.7, 1);
    expect(armAngleForRadius(TT.REND)).toBeCloseTo(145.01, 1);
    expect(TT.REST).toBe(100);
  });

  it("a forgáspont 245, a kar 262 egységre: a túlnyúlás 17 egység, a tű minden pozícióban eléri a barázdát", () => {
    const d = Math.hypot(TT.C[0] - TT.P[0], TT.C[1] - TT.P[1]);
    expect(d).toBeCloseTo(244.86, 1);
    expect(TT.L - d).toBeGreaterThan(10);
    expect(TT.L - d).toBeLessThan(25);
    // a pozíció nélküli sugár a lemez közepe
    expect(TT.RMID).toBe((TT.RSTART + TT.REND) / 2);
  });

  it("nyugalomban a tű a tányéron (175) kívül van", () => {
    const tip = stylusPoint(TT.REST);
    expect(dist(tip, TT.C)).toBeGreaterThan(175 + 20);
  });

  it("a kar a lemez végéig befelé (növekvő szöggel) halad", () => {
    let prev = -Infinity;
    for (let p = 0; p <= 1.0001; p += 0.05) {
      const a = armAngleForRadius(grooveRadius(p));
      expect(a).toBeGreaterThan(prev);
      prev = a;
    }
  });

  it("álló gépnél a támaszon, pozíció nélkül a lemez közepén", () => {
    expect(armTargetAngle("stopped", 0.4)).toBe(TT.REST);
    expect(armTargetAngle("playing", null)).toBeCloseTo(armAngleForRadius(TT.RMID), 9);
    expect(armTargetAngle("paused", 1)).toBeCloseTo(armAngleForRadius(TT.REND), 9);
  });

  it("a kar beállása: kevesebb mozgásnál azonnal", () => {
    expect(stepArm(87, 120, 1 / 60, true)).toBe(120);
    const a = stepArm(87, 120, 1 / 60);
    expect(a).toBeGreaterThan(87);
    expect(a).toBeLessThan(120);
  });
});

describe("forgás és segédfüggvények", () => {
  it("indulás 0,35 s-os időállandóval; álló célnál pontosan 0", () => {
    expect(stepSpin(0, 1, 0.35)).toBeCloseTo(1 - Math.exp(-1), 6);
    let s = 1;
    for (let i = 0; i < 300; i++) s = stepSpin(s, 0, 1 / 60);
    expect(s).toBe(0);
  });

  it("progressOf: hossz nélkül null, különben 0…1", () => {
    expect(progressOf(10, 0)).toBeNull();
    expect(progressOf(null, 100)).toBeNull();
    expect(progressOf(50, 100)).toBe(0.5);
    expect(progressOf(150, 100)).toBe(1);
  });

  it("formatClock", () => {
    expect(formatClock(null)).toBe("–:––");
    expect(formatClock(5.9)).toBe("0:05");
    expect(formatClock(125)).toBe("2:05");
    expect(formatClock(3725)).toBe("1:02:05");
  });
});

describe("LED-sáv és kompakt csík skála (−60…0 dBFS)", () => {
  it("36 szegmenses küszöbtábla szigorúan monoton, −18 dBFS a 12. index, CLIP 0 dBFS", () => {
    expect(LED_COUNT).toBe(36);
    expect(CLIP_DB).toBe(0);
    expect(LED_THRESHOLDS[0]).toBe(-60);
    expect(LED_THRESHOLDS[12]).toBe(-18);
    expect(LED_THRESHOLDS[LED_COUNT - 1]).toBe(0);
    for (let i = 1; i < LED_COUNT; i++) {
      expect(LED_THRESHOLDS[i]!).toBeGreaterThan(LED_THRESHOLDS[i - 1]!);
    }
  });

  it("dbToLedCount és dbToLedIndex határértékek", () => {
    expect(dbToLedCount(-120)).toBe(0);
    expect(dbToLedCount(-60.01)).toBe(0);
    expect(dbToLedIndex(-60.01)).toBe(-1);
    expect(dbToLedCount(Number.NaN)).toBe(0);
    expect(dbToLedCount(Number.NEGATIVE_INFINITY)).toBe(0);
    expect(dbToLedCount(-60)).toBe(1);
    expect(dbToLedIndex(-60)).toBe(0);
    expect(dbToLedCount(-18)).toBe(13);
    expect(dbToLedIndex(-18)).toBe(12);
    expect(dbToLedCount(-3)).toBe(26);
    expect(dbToLedIndex(-3)).toBe(25);
    expect(dbToLedCount(-0.2)).toBe(35);
    expect(dbToLedCount(0)).toBe(36);
    expect(dbToLedIndex(0)).toBe(35);
    expect(dbToLedCount(3)).toBe(36);
  });

  it("ledZoneOf zónahatárok (−18 és −3 dBFS)", () => {
    expect(ledZoneOf(-60)).toBe("lo");
    expect(ledZoneOf(-18.1)).toBe("lo");
    expect(ledZoneOf(-18)).toBe("mid");
    expect(ledZoneOf(-3.1)).toBe("mid");
    expect(ledZoneOf(-3)).toBe("hi");
    expect(ledZoneOf(0)).toBe("hi");
  });

  it("dbToCompactFraction határértékek és monotonitás", () => {
    expect(dbToCompactFraction(-120)).toBe(0);
    expect(dbToCompactFraction(-60)).toBe(0);
    expect(dbToCompactFraction(Number.NaN)).toBe(0);
    expect(dbToCompactFraction(-18)).toBeCloseTo(0.42, 6);
    expect(dbToCompactFraction(0)).toBe(1);
    expect(dbToCompactFraction(2)).toBe(1);
    let prev = -1;
    for (let db = -60; db <= 0; db += 3) {
      const f = dbToCompactFraction(db);
      expect(f).toBeGreaterThan(prev);
      prev = f;
    }
  });
});
