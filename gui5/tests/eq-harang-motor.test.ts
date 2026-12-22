/**
 * A felület harang-előnézete a motor válaszához mérve. A mintaadat a motor saját `ee::Equalizer::response` értéke
 * (RLC BT harang, 48 kHz; 92 eset: 4 frekvencia × 5 Q × 4 erősítés, és x2–x4 meredekség), nem a felület képletéből való.
 */
import fs from "node:fs";
import path from "node:path";
import { describe, expect, it } from "vitest";
import { compileBands, engineBellQToRbj, evalCompiledAt } from "@/dsp/eqMath";

interface Fixture {
  sr: number;
  freqs: number[];
  cases: Array<{ freq: number; gain: number; q: number; slope: number; db: number[] }>;
}
const fx = JSON.parse(fs.readFileSync(path.resolve(__dirname, "fixtures/motor-harang-48k.json"), "utf8")) as Fixture;
const bell = (c: { freq: number; gain: number; q: number; slope: number }, mode: number) => {
  const band = compileBands([{ type: 1, mode, slope: c.slope, freq: c.freq, gain: c.gain, q: c.q, width: 4 }], fx.sr);
  return fx.freqs.map((f) => evalCompiledAt(band, f, fx.sr).magDb);
};
const maxDiff = (a: readonly number[], b: readonly number[]) => Math.max(...a.map((v, i) => Math.abs(v - b[i]!)));

describe("RLC (BT) harang: a rajzolt görbe a motor válasza", () => {
  it("minden esetben legfeljebb 0,1 dB eltérés (emelés, vágás, x1–x4)", () => {
    expect(fx.cases.length).toBe(92);
    expect(fx.cases.some((c) => c.gain > 0) && fx.cases.some((c) => c.gain < 0)).toBe(true);
    const worst = fx.cases
      .map((c) => ({ c: `${c.freq} Hz ${c.gain} dB Q${c.q} x${c.slope + 1}`, d: maxDiff(bell(c, 0), c.db) }))
      .sort((a, b) => b.d - a.d);
    expect(worst.filter((w) => w.d > 0.1)).toEqual([]);
  });

  it("a mintaadat szigorú: az átszámítás nélküli RBJ (6-os mód) a legtöbb esetben 0,1 dB fölött téved", () => {
    const x1 = fx.cases.filter((c) => c.slope === 0);
    expect(x1.filter((c) => maxDiff(bell(c, 6), c.db) > 0.1).length).toBeGreaterThan(x1.length / 2);
  });

  it("az átszámítás: q = (1 + 2Q) / (2·√(G + 1/G)), emelésre és vágásra ugyanaz", () => {
    const g = 10 ** (6 / 20);
    expect(engineBellQToRbj(4, 6)).toBeCloseTo(9 / (2 * Math.sqrt(g + 1 / g)), 10);
    expect(engineBellQToRbj(4, -6)).toBeCloseTo(engineBellQToRbj(4, 6), 10);
  });

  it("az APO (DR) harang (illesztő, importált profil) változatlanul az RBJ-képlet", () => {
    const [f0, gain, q] = [1000, 6, 1.41];
    const A = 10 ** (gain / 40);
    const w0 = (2 * Math.PI * f0) / fx.sr;
    const alpha = Math.sin(w0) / (2 * q);
    const want = fx.freqs.map((f) => {
      const w = (2 * Math.PI * f) / fx.sr;
      const mag2 = (b0: number, b1: number, b2: number) =>
        (b0 + b1 * Math.cos(w) + b2 * Math.cos(2 * w)) ** 2 + (b1 * Math.sin(w) + b2 * Math.sin(2 * w)) ** 2;
      const b1 = -2 * Math.cos(w0);
      return 10 * Math.log10(mag2(1 + alpha * A, b1, 1 - alpha * A) / mag2(1 + alpha / A, b1, 1 - alpha / A));
    });
    expect(maxDiff(bell({ freq: f0, gain, q, slope: 0 }, 6), want)).toBeLessThan(1e-6);
  });
});
