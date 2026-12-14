import { beforeEach, describe, expect, it } from "vitest";
import {
  DEFAULT_FREQ_RANGE,
  FREQ_RANGE_OPTIONS,
  formatFreqTick,
  loadFreqRange,
  makeFreqAxis,
  saveFreqRange,
  STORAGE_EQ_FREQ_RANGE,
} from "@/dsp/freqAxis";

describe("freqAxis (J2 közös frekvenciatengely)", () => {
  beforeEach(() => {
    localStorage.clear();
  });

  it("mentett érték nélkül és érvénytelen mentett értéknél is 1 Hz–24 kHz log az alapértelmezett", () => {
    expect(DEFAULT_FREQ_RANGE).toBe("1-24k");
    expect(loadFreqRange()).toBe("1-24k");

    localStorage.setItem(STORAGE_EQ_FREQ_RANGE, "invalid-range");
    expect(loadFreqRange()).toBe("1-24k");

    saveFreqRange("0-24k");
    expect(loadFreqRange()).toBe("0-24k");

    saveFreqRange("20-20k");
    expect(loadFreqRange()).toBe("20-20k");
  });

  it.each(FREQ_RANGE_OPTIONS)("makeFreqAxis(%s) szigorúan monoton és megfordítható", (id) => {
    const axis = makeFreqAxis(id);
    expect(axis.toU(axis.fMin)).toBeCloseTo(0, 6);
    expect(axis.toU(axis.fMax)).toBeCloseTo(1, 6);
    expect(axis.toF(0)).toBeCloseTo(axis.fMin, 4);
    expect(axis.toF(1)).toBeCloseTo(axis.fMax, 2);

    const probes = [axis.fMin, 20, 50, 100, 250, 1000, 4000, 10000, 20000, axis.fMax].filter(
      (f) => f >= axis.fMin && f <= axis.fMax
    );
    let prevU = -1;
    for (const f of probes) {
      const u = axis.toU(f);
      expect(u).toBeGreaterThanOrEqual(prevU);
      const back = axis.toF(u);
      expect(back).toBeCloseTo(f, f >= 1000 ? 0 : 2);
      prevU = u;
    }

    // u -> f monotonitás
    let prevF = -1;
    for (let i = 0; i <= 40; i++) {
      const f = axis.toF(i / 40);
      expect(f).toBeGreaterThanOrEqual(prevF);
      prevF = f;
    }
  });

  it("mindhárom tartomány fő- és mellékrácsa a tartományon belül van és helyes végpontokat tartalmaz", () => {
    const a1 = makeFreqAxis("1-24k");
    expect(a1.majorTicks[0]).toBe(1);
    expect(a1.majorTicks[a1.majorTicks.length - 1]).toBe(24000);
    expect(a1.majorTicks).toContain(20);
    expect(a1.majorTicks).toContain(20000);
    expect(a1.minorTicks).toContain(30);
    expect(a1.minorTicks).toContain(3000);

    const a20 = makeFreqAxis("20-20k");
    expect(a20.majorTicks[0]).toBe(20);
    expect(a20.majorTicks[a20.majorTicks.length - 1]).toBe(20000);
    expect(a20.minorTicks.every((f) => f > 20 && f < 20000)).toBe(true);

    const a0 = makeFreqAxis("0-24k");
    expect(a0.majorTicks[0]).toBe(0);
    expect(a0.majorTicks[a0.majorTicks.length - 1]).toBe(24000);
    expect(a0.minorTicks).toContain(1);
    expect(a0.minorTicks).toContain(90);
  });

  it("formatFreqTick helyesen formáz Hz és kHz értékeket", () => {
    expect(formatFreqTick(0)).toBe("0");
    expect(formatFreqTick(20)).toBe("20");
    expect(formatFreqTick(1000)).toBe("1k");
    expect(formatFreqTick(24000)).toBe("24k");
  });
});
