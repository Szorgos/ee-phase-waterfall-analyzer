import { describe, expect, it } from "vitest";
import { blurTaps, compactTargetWorks, superSample, VisualGlow } from "@/dsp/visual/glow";
import { GpuTimer, QualityGovernor, qualitySteps, WINDOW_FRAMES, type QualityLevel } from "@/dsp/visual/governor";

const FRAME = 1000 / 60;

/** `n` mérési ablaknyi képkocka; a visszaadott tömb az ablakonkénti lépcső. */
function windows(g: QualityGovernor, n: number, interval: number, gpu: number | null): number[] {
  const out: number[] = [];
  for (let w = 0; w < n; w++) {
    const expected = 1000 / g.quality.fps;
    for (let i = 0; i < WINDOW_FRAMES; i++) g.frame(interval * (60 / g.quality.fps), expected, gpu);
    out.push(g.step);
  }
  return out;
}

describe("Fényjáték – automatikus visszavétel", () => {
  it("a lépcsők soha nem kérnek többet a választottnál; előbb túlrajzolás, majd képsebesség, végül ragyogás", () => {
    for (const level of [1, 2, 3, 4] as QualityLevel[]) {
      const steps = qualitySteps(level, true);
      for (let i = 1; i < steps.length; i++) {
        const a = steps[i - 1]!;
        const b = steps[i]!;
        expect(b.canvasLevel).toBeLessThanOrEqual(a.canvasLevel);
        expect(b.ssMax).toBeLessThanOrEqual(a.ssMax);
        expect(b.fps).toBeLessThanOrEqual(a.fps);
        expect(Number(b.glow)).toBeLessThanOrEqual(Number(a.glow));
      }
    }
    expect(qualitySteps(3, true).map((q) => [q.ssMax, q.fps, q.glow])).toEqual([
      [2, 60, true],
      [1.25, 60, true],
      [1, 60, true],
      [1, 30, true],
      [1, 30, false],
    ]);
    expect(qualitySteps(1, true)).toEqual([{ canvasLevel: 1, ssMax: 1, fps: 30, glow: false }]);
  });

  it("a 4-es fokozatnál csak a túlrajzolás csökken, és csak akadozásnál", () => {
    for (const q of qualitySteps(4, true)) expect([q.fps, q.glow]).toEqual([60, true]);
    const g = new QualityGovernor(4, true);
    windows(g, 10, FRAME, 15);
    expect(g.step).toBe(0);
    windows(g, 20, FRAME * 2, 15);
    expect(g.step).toBe(g.steps.length - 1);
    expect(g.quality).toEqual({ canvasLevel: 3, ssMax: 1, fps: 60, glow: true });
  });

  it("tartósan sok videokártya-idő akadozás nélkül is visszavesz, egyetlen rossz ablak nem", () => {
    const g = new QualityGovernor(3, true);
    windows(g, 1, FRAME, 14);
    windows(g, 1, FRAME, 3);
    expect(g.step).toBe(0);
    windows(g, 2, FRAME, 14);
    expect(g.step).toBe(1);
  });

  it("hiszterézis: a két küszöb közötti terhelésnél marad, visszalépni csak hosszabb nyugalom után lép", () => {
    const g = new QualityGovernor(3, true);
    windows(g, 2, FRAME, 14);
    expect(g.step).toBe(1);
    windows(g, 40, FRAME, 8);
    expect(g.step).toBe(1);
    const history = windows(g, 9, FRAME, 2);
    expect(history.slice(0, 7).every((s) => s === 1)).toBe(true);
    expect(g.step).toBe(0);
  });

  it("visszaesés után egyre ritkábban próbálkozik (nem ugrál oda-vissza)", () => {
    const g = new QualityGovernor(3, true);
    const changes: number[] = [];
    let prev = 0;
    // Olyan gép, amely a 0. lépcsőn mindig akad, az 1. lépcsőn bőven bírja
    for (let w = 0; w < 600; w++) {
      const bad = g.step === 0;
      for (let i = 0; i < WINDOW_FRAMES; i++) g.frame(bad ? FRAME * 2 : FRAME, FRAME, 2);
      if (g.step !== prev) changes.push(w);
      prev = g.step;
    }
    const gaps = changes.slice(1).map((w, i) => w - changes[i]!);
    expect(Math.max(...gaps)).toBeGreaterThan(100);
    expect(changes.length).toBeLessThan(20);
  });

  it("videokártya-időmérés nélkül a képkockaidőből dolgozik, és lassabban lép vissza", () => {
    const g = new QualityGovernor(3, true);
    windows(g, 2, FRAME * 1.8, null);
    expect(g.step).toBe(1);
    windows(g, 30, FRAME, null);
    expect(g.step).toBe(1);
    windows(g, 15, FRAME, null);
    expect(g.step).toBe(0);
  });

  it("a félbehagyott ablak eldobható, a lépcső megmarad", () => {
    const g = new QualityGovernor(3, true);
    windows(g, 2, FRAME * 2, null);
    for (let i = 0; i < WINDOW_FRAMES - 1; i++) g.frame(FRAME * 3, FRAME);
    g.resetWindow();
    expect(g.frame(FRAME, FRAME)).toBe(false);
    expect(g.step).toBe(1);
  });

  it("időmérő: kiterjesztés nélkül null", () => {
    expect(GpuTimer.create(undefined)).toBeNull();
    expect(GpuTimer.create({ createQuery: () => ({}), getExtension: () => null })).toBeNull();
  });
});

describe("Fényjáték – ragyogás rajzcélja és elmosása", () => {
  class Target {
    texture = {};
    constructor(_w: number, _h: number, readonly opts: { format: number }) {}
    setSize() {}
    dispose() {}
  }
  const T = { WebGLRenderTarget: Target, RGBAFormat: 1023, HalfFloatType: 1016, LinearFilter: 1006 };
  const allocated: number[] = [];
  const renderer = (status: number, error = 0) => {
    let pending = 0;
    const gl = {
      FRAMEBUFFER: 1,
      FRAMEBUFFER_COMPLETE: 2,
      NO_ERROR: 0,
      TEXTURE_2D: 3,
      R11F_G11F_B10F: 35898,
      RGB: 6407,
      HALF_FLOAT: 5131,
      texImage2D: (_t: number, _l: number, internal: number) => {
        allocated.push(internal);
        pending = error;
      },
      getError: () => {
        const e = pending;
        pending = 0;
        return e;
      },
      checkFramebufferStatus: () => status,
    };
    return {
      setRenderTarget() {},
      getContext: () => gl,
      properties: { get: () => ({ __webglTexture: {} }) },
      state: { bindTexture() {}, unbindTexture() {} },
    };
  };

  it("a 4 bájtos rajzcél csak hibátlan foglalás és teljes framebuffer esetén használható", () => {
    expect(compactTargetWorks(T, renderer(2))).toBe(true);
    expect(allocated.at(-1)).toBe(35898);
    expect(compactTargetWorks(T, renderer(3))).toBe(false);
    expect(compactTargetWorks(T, renderer(2, 1282))).toBe(false);
    expect(compactTargetWorks(T, { setRenderTarget() {} })).toBe(false);
    expect(VisualGlow.create({} as any, {}, [0, 0, 0])).toBeNull();
  });
  it("a túlrajzolás felső korlátja érvényesül", () => {
    expect(superSample(800, 500, 1.25)).toBe(1.25);
    expect(superSample(800, 500, 1)).toBe(1);
    expect(superSample(3840, 2160, 2)).toBe(1);
  });

  it("a 9 kiolvasásos elmosás ugyanazt adja, mint a 15 mintás", () => {
    const src = Array.from({ length: 64 }, (_, i) => Math.abs(Math.sin(i * 12.9898) * 43758.5453) % 1);
    const linear = (x: number) => {
      const i = Math.floor(x);
      return src[i]! * (1 - (x - i)) + src[i + 1]! * (x - i);
    };
    for (let x = 10; x < 50; x++) {
      let full = 0;
      let sum = 0;
      for (let i = -7; i <= 7; i++) {
        const w = Math.exp((-0.5 * i * i) / 9);
        full += src[x + i]! * w;
        sum += w;
      }
      let fast = src[x]!;
      let norm = 1;
      for (const [o, w] of blurTaps()) {
        fast += (linear(x + o) + linear(x - o)) * w;
        norm += 2 * w;
      }
      expect(fast / norm).toBeCloseTo(full / sum, 10);
    }
  });
});
