import { describe, expect, it } from "vitest";
import { planUpscale, UPSCALE_MAX_LONG, UPSCALE_TARGET_SHORT } from "@/utils/coverUpscale";

describe("borító-felskálázás döntése (planUpscale)", () => {
  it("kis négyzetes borítót a célméretre visz, a képarány megmarad", () => {
    expect(planUpscale(300, 300)).toEqual({ outW: UPSCALE_TARGET_SHORT, outH: UPSCALE_TARGET_SHORT });
  });

  it("széles videóképnél a rövidebb oldal a mérvadó, de a hosszabb oldal nem lépi túl a felső korlátot", () => {
    const p = planUpscale(320, 180)!;
    expect(p).not.toBeNull();
    expect(p.outW).toBeLessThanOrEqual(UPSCALE_MAX_LONG);
    expect(p.outW / p.outH).toBeCloseTo(320 / 180, 2);
    expect(p.outH).toBeGreaterThan(180);
  });

  it("elég nagy képet nem skáláz", () => {
    expect(planUpscale(800, 800)).toBeNull();
    expect(planUpscale(1200, 1200)).toBeNull();
  });

  it("érvénytelen méretre nem ad tervet", () => {
    expect(planUpscale(0, 0)).toBeNull();
    expect(planUpscale(Number.NaN, 100)).toBeNull();
    expect(planUpscale(1, 500)).toBeNull();
  });

  it("nagyon széles képnél, ahol a felső korlát miatt alig nőne, nem skáláz", () => {
    expect(planUpscale(2000, 700)).toBeNull();
  });
});
