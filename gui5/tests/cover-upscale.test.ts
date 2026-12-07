import { describe, expect, it } from "vitest";
import { detectPillarbox, planUpscale, UPSCALE_MAX_LONG, UPSCALE_TARGET_SHORT } from "@/utils/coverUpscale";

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

type Px = (x: number, y: number) => [number, number, number];
function makeImg(w: number, h: number, px: Px): Uint8ClampedArray {
  const a = new Uint8ClampedArray(w * h * 4);
  for (let y = 0; y < h; y++)
    for (let x = 0; x < w; x++) {
      const [r, g, b] = px(x, y);
      const i = (y * w + x) * 4;
      a[i] = r;
      a[i + 1] = g;
      a[i + 2] = b;
      a[i + 3] = 255;
    }
  return a;
}
// Determinisztikus „JPEG-zaj” (±2).
const noise = (x: number, y: number) => ((x * 7 + y * 13) % 5) - 2;
const W = 320;
const H = 180;
const side = (W - H) / 2;
const cover: Px = (x, y) => [(x * 3) % 256, (y * 5) % 256, ((x + y) * 2) % 256];

describe("egyszínű oldalsávok felismerése (detectPillarbox)", () => {
  it("sávos 16:9-es képből a középső négyzetet vágja ki", () => {
    const img = makeImg(W, H, (x, y) =>
      x < side || x >= W - side ? [12 + noise(x, y), 12 + noise(x, y), 12 + noise(x, y)] : cover(x, y),
    );
    expect(detectPillarbox(img, W, H)).toEqual({ x: side, y: 0, w: H, h: H });
  });

  it("egyszínű képet nem vág", () => {
    expect(detectPillarbox(makeImg(W, H, () => [12, 12, 12]), W, H)).toBeNull();
  });

  it("színátmenetes széles képet nem vág", () => {
    expect(detectPillarbox(makeImg(W, H, (x) => [Math.round((x / W) * 255), 80, 120]), W, H)).toBeNull();
  });

  it("négyzetes képet nem vág", () => {
    expect(detectPillarbox(makeImg(H, H, cover), H, H)).toBeNull();
  });

  it("ha csak az egyik oldal egyszínű, nem vág", () => {
    const img = makeImg(W, H, (x, y) => (x < side ? [12, 12, 12] : cover(x, y)));
    expect(detectPillarbox(img, W, H)).toBeNull();
  });
});