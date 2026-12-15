/**
 * signalPathBadge.test.ts – F5: upsample.active csak szóló lejátszónál számít.
 */
import { describe, expect, it } from "vitest";
import { computeSignalBadge, detectSignalConversion } from "./signalPathBadge";

describe("detectSignalConversion (F5)", () => {
  it("álló lejátszónál (playerRate = 0), upsample.active = true és 1:1 rendszerhang mellett nincs átalakítás", () => {
    const status = {
      path: { transparent: true, playerRate: 0 },
      upsample: { active: true, srcRate: 44100, targetRate: 192000 },
      liveUpsample: { active: true, ownEngine: true, converter: "none" as const },
    };
    const conv = detectSignalConversion(status, undefined);
    expect(conv).toBeNull();
    expect(computeSignalBadge(true, false, true, conv).kind).toBe("bitperfect");
  });

  it("szóló lejátszónál (playerRate > 0) és upsample.active = true mellett van átalakítás", () => {
    const status = {
      path: { transparent: true, playerRate: 192000 },
      upsample: { active: true, srcRate: 44100, targetRate: 192000 },
    };
    const conv = detectSignalConversion(status, { rate: 44100 });
    expect(conv).toBe("upsample");
    expect(computeSignalBadge(true, false, true, conv).kind).toBe("live");
  });
});
