import { describe, expect, it } from "vitest";
import {
  absorption,
  absorptionCurve,
  FLOW_RESISTIVITY,
  GOOD_ABSORPTION,
  octaveAbsorption,
  reflectionChangeDb,
  type AbsorberLayer,
} from "@/dsp/porousAbsorber";

type C = [number, number];
const mul = (a: C, b: C): C => [a[0] * b[0] - a[1] * b[1], a[0] * b[1] + a[1] * b[0]];
const div = (a: C, b: C): C => {
  const n = b[0] ** 2 + b[1] ** 2;
  return [(a[0] * b[0] + a[1] * b[1]) / n, (a[1] * b[0] - a[0] * b[1]) / n];
};

interface MikiForm {
  scale: number;
  zr: number;
  zi: number;
  kr: number;
  ki: number;
}
/** Az f/σ-ra felírt, három tizedesre kerekített alak (ezt használja a modul). */
const BY_X: MikiForm = { scale: 1, zr: 0.07, zi: 0.107, kr: 0.109, ki: 0.16 };
/** Az irodalom másik szokásos alakja, 10³·f/σ hatványaival. */
const BY_1000X: MikiForm = { scale: 1000, zr: 5.5, zi: 8.43, kr: 7.81, ki: 11.41 };

/**
 * Független ellenőrzés: a hangnyomás és a merőleges sebesség hullámegyenlete a merev faltól kifelé, lépésenként
 * (Runge–Kutta) integrálva. Nincs benne tangens, impedancia-átviteli képlet és komplex gyök. A Miki-együtthatók
 * kívülről jönnek.
 */
function marched({ flowResistivity, thickness, airGap }: AbsorberLayer, f: number, cos: number, m: MikiForm): number {
  const k0 = (2 * Math.PI * f) / 343;
  const sin2 = 1 - cos * cos;
  const y = (m.scale * f) / flowResistivity;
  const z: C = [1 + m.zr * y ** -0.632, -m.zi * y ** -0.632];
  const k: C = [k0 * (1 + m.kr * y ** -0.618), -k0 * m.ki * y ** -0.618];
  let p: C = [1, 0];
  let v: C = [0, 0];
  const march = (length: number, zz: C, kk: C) => {
    if (length === 0) return;
    const j: C = [0, 1];
    const dpv = mul(j, mul(zz, kk));
    const k2 = mul(kk, kk);
    const dvp = mul(j, div([k2[0] - k0 * k0 * sin2, k2[1]], mul(zz, kk)));
    const N = 4000;
    const h = length / N;
    const at = (a: C, b: C, s: number): C => [a[0] + b[0] * s, a[1] + b[1] * s];
    for (let i = 0; i < N; i++) {
      const p1 = mul(dpv, v), v1 = mul(dvp, p);
      const p2 = mul(dpv, at(v, v1, h / 2)), v2 = mul(dvp, at(p, p1, h / 2));
      const p3 = mul(dpv, at(v, v2, h / 2)), v3 = mul(dvp, at(p, p2, h / 2));
      const p4 = mul(dpv, at(v, v3, h)), v4 = mul(dvp, at(p, p3, h));
      const sum = (a: C, b: C, c: C, d: C): C => [a[0] + 2 * b[0] + 2 * c[0] + d[0], a[1] + 2 * b[1] + 2 * c[1] + d[1]];
      p = at(p, sum(p1, p2, p3, p4), h / 6);
      v = at(v, sum(v1, v2, v3, v4), h / 6);
    }
  };
  march(airGap, [1, 0], [k0, 0]);
  march(thickness, z, k);
  // a beeső és a visszavert hullám szétválasztása a réteg előtt: p = b + r, v = cos·(b − r)
  const u: C = [v[0] / cos, v[1] / cos];
  const back = Math.hypot(p[0] - u[0], p[1] - u[1]);
  const forth = Math.hypot(p[0] + u[0], p[1] + u[1]);
  return 1 - (back / forth) ** 2;
}

const layer = (flowResistivity: number, thickness: number, airGap = 0): AbsorberLayer => ({ flowResistivity, thickness, airGap });

describe("porózus elnyelő (Miki)", () => {
  it("minden választható panelnél, több szögben egyezik a lépésenként integrált hullámegyenlettel", () => {
    for (const s of Object.values(FLOW_RESISTIVITY)) {
      for (const d of [0.05, 0.1, 0.15]) {
        for (const g of [0, 0.05, 0.1]) {
          for (const cos of [1, 0.7, 0.3]) {
            for (const f of [40, 250, 1000, 4000]) {
              const l = layer(s, d, g);
              expect(absorption(l, f, cos), `${s} ${d} ${g} ${cos} ${f}`).toBeCloseTo(marched(l, f, cos, BY_X), 5);
              // a két alak csak az együtthatók kerekítésében tér el: 1 százalékponton belül
              expect(Math.abs(absorption(l, f, cos) - marched(l, f, cos, BY_1000X))).toBeLessThan(0.01);
            }
          }
        }
      }
    }
  });

  it("a külön (Pythonban) kiszámolt értékek: 12 000 Pa·s/m², 10 cm + 10 cm légrés, merőleges és 45°", () => {
    const l = layer(12000, 0.1, 0.1);
    const row = (cos: number) => [125, 250, 500, 1000].map((f) => Number(absorption(l, f, cos).toFixed(2)));
    expect(row(1)).toEqual([0.61, 0.85, 0.86, 0.94]);
    expect(row(Math.SQRT1_2)).toEqual([0.58, 0.88, 0.97, 0.96]);
  });

  it("határesetek: réteg nélkül és a fallal párhuzamos hangnál 0; vékonyodva 0-hoz tart; mindig 0 és 1 között marad", () => {
    expect(absorption(layer(12000, 0, 0.1), 1000)).toBe(0);
    expect(absorption(layer(12000, 0.1), 1000, 0)).toBe(0);
    expect(absorption(layer(12000, 1e-6), 1000)).toBeLessThan(1e-3);
    // 1715 Hz: a 10 cm-es légrés éppen fél hullámhossz (a légrés impedanciája végtelen)
    for (const f of [20, 1715, 3430, 20000]) {
      for (const cos of [1, 0.5, 0.01]) {
        const a = absorption(layer(7000, 0.05, 0.1), f, cos);
        expect(a).toBeGreaterThanOrEqual(0);
        expect(a).toBeLessThanOrEqual(1);
      }
    }
    // a vastag, erősen csillapító réteg sem csordul túl
    expect(absorption(layer(100000, 5), 20000)).toBeGreaterThan(0.5);
  });

  it("a légrés és a vastagabb réteg mélyebbre viszi a határt; a határ fölött végig legalább 80%", () => {
    const from = (d: number, g: number) => {
      const c = absorptionCurve(layer(12000, d, g));
      const i = c.freqs.indexOf(c.goodFrom!);
      expect(i).toBeGreaterThan(0);
      expect(c.values[i - 1]!).toBeLessThan(GOOD_ABSORPTION);
      expect(Math.min(...c.values.slice(i))).toBeGreaterThanOrEqual(GOOD_ABSORPTION);
      return c.goodFrom!;
    };
    // vékony réteg nagy légréssel: 1,2 kHz körül visszaesik, ezt a jelző kimondja
    const dip = absorptionCurve(layer(7000, 0.05, 0.1));
    expect(dip.goodFrom).toBeLessThan(320);
    expect(dip.steady).toBe(false);
    expect(absorptionCurve(layer(12000, 0.1)).steady).toBe(true);
    expect(from(0.05, 0.05)).toBeLessThan(from(0.05, 0));
    expect(from(0.1, 0)).toBeLessThan(from(0.05, 0));
    expect(from(0.1, 0)).toBeGreaterThan(320);
    expect(from(0.1, 0)).toBeLessThan(350);
  });

  it("a visszavert hang szintje az oktáv átlagos elnyeléséből: 90% elnyelés −10 dB; a csökkenés legfeljebb 20 dB", () => {
    const l = layer(12000, 0.1);
    const a = octaveAbsorption(l, 1000);
    expect(10 ** (reflectionChangeDb(l, 1000) / 10)).toBeCloseTo(1 - a, 6);
    expect(reflectionChangeDb(layer(12000, 0), 1000)).toBeCloseTo(0, 9);
    expect(reflectionChangeDb(layer(3000, 1), 8000)).toBeGreaterThanOrEqual(-20);
  });
});
