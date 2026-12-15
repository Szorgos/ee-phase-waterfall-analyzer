import { describe, expect, it } from "vitest";
import type { AnalogLevels, AnalogMediaView } from "./analogFeed";
import { REEL, reelOmega } from "./analogMath";
import { initialMotion, motionNeedsFrames, stepMotion, type AnalogFrameInput, type AnalogMotionState } from "./analogMotion";

/** Csendes bemenet (a tű nem mozdul). */
const QUIET: AnalogLevels = {
  rmsL: -120,
  rmsR: -120,
  peakL: -120,
  peakR: -120,
  peak: -120,
  perChannel: true,
  perChannelKnown: true,
  fresh: false,
  peakLampL: false,
  peakLampR: false,
  peakHoldL: -120,
  peakHoldR: -120,
  clipL: false,
  clipR: false,
};

function input(state: AnalogMediaView["state"], reducedMotion = false): AnalogFrameInput {
  const media: AnalogMediaView = {
    source: state === "stopped" ? "none" : "player",
    state,
    position: 40,
    duration: 100,
    progress: 0.4,
    positionFrom: "player",
    spinFromSignal: false,
  };
  return { levels: QUIET, media, reducedMotion };
}

function run(s: AnalogMotionState, inp: AnalogFrameInput, seconds: number, dt = 1 / 60): AnalogMotionState {
  let st = s;
  for (let t = 0; t < seconds - 1e-9; t += dt) st = stepMotion(st, inp, dt);
  return st;
}

/** Két szög különbsége (fok) a −180…180 tartományban. */
const delta = (a: number, b: number) => ((((b - a) % 360) + 540) % 360) - 180;

describe("stepMotion (G2): terelőgörgők és nyomógörgő", () => {
  it("álló gép: a görgők állnak, a nyomógörgő elengedve", () => {
    const s = initialMotion();
    expect(s.rollerDeg).toBe(0);
    expect(s.pinchDeg).toBe(0);
    expect(s.pinch).toBe(0);
    const after = run(s, input("stopped"), 1);
    expect(after.rollerDeg).toBe(0);
    expect(after.pinchDeg).toBe(0);
    expect(after.pinch).toBe(0);
  });

  it("lejátszás: a nyomógörgő 0,35 s alatt a tengelyhez szorul, a görgők a szalagsebességgel forognak", () => {
    // τ = 0,05 s: 0,2 s után ~98 %-on áll, a 0,002-es küszöb alatt (~0,31 s) pattan a végállásba
    let s = run(initialMotion(), input("playing"), 0.2);
    expect(s.pinch).toBeGreaterThan(0.95);
    expect(s.pinch).toBeLessThan(1);
    s = run(s, input("playing"), 0.15);
    expect(s.pinch).toBe(1);
    s = run(s, input("playing"), 3); // a forgás felpörög (0,35 s-os időállandó)
    expect(s.spin).toBe(1);
    const a = s;
    const b = stepMotion(a, input("playing"), 1 / 30);
    const deg = 180 / Math.PI;
    // terelőgörgő: negatív irány (a szalag alatta balról jobbra fut), ω = v / r
    expect(delta(a.rollerDeg, b.rollerDeg)).toBeCloseTo((-reelOmega(REEL.ROLLER_R) * deg) / 30, 6);
    // nyomógörgő: pozitív irány (a szalag a tetején fut), a kisebb sugár miatt gyorsabban
    expect(delta(a.pinchDeg, b.pinchDeg)).toBeCloseTo((reelOmega(REEL.PINCH_R) * deg) / 30, 6);
    expect(Math.abs(delta(a.pinchDeg, b.pinchDeg))).toBeGreaterThan(Math.abs(delta(a.rollerDeg, b.rollerDeg)));
    // a szögek 0…360 között maradnak
    for (const x of [b.rollerDeg, b.pinchDeg]) {
      expect(x).toBeGreaterThanOrEqual(0);
      expect(x).toBeLessThan(360);
    }
  });

  it("a forgás képkocka-ütemtől független: 1 s 60 és 30 kocka/s mellett ugyanannyi", () => {
    const base = run(initialMotion(), input("playing"), 3);
    const at60 = run(base, input("playing"), 1, 1 / 60);
    const at30 = run(base, input("playing"), 1, 1 / 30);
    expect(Math.abs(delta(at60.rollerDeg, at30.rollerDeg))).toBeLessThan(1e-6);
    expect(Math.abs(delta(at60.pinchDeg, at30.pinchDeg))).toBeLessThan(1e-6);
  });

  it("szünet: a nyomógörgő elenged, a görgők lelassulnak és megállnak; utána nem kell képkocka", () => {
    let s = run(initialMotion(), input("playing"), 3);
    s = stepMotion(s, input("paused"), 1 / 60);
    expect(s.pinch).toBeGreaterThan(0);
    expect(s.pinch).toBeLessThan(1);
    expect(motionNeedsFrames(s, input("paused"))).toBe(true);
    s = run(s, input("paused"), 4);
    expect(s.pinch).toBe(0);
    expect(s.spin).toBe(0);
    const r = s.rollerDeg;
    s = run(s, input("paused"), 1);
    expect(s.rollerDeg).toBe(r);
    expect(motionNeedsFrames(s, input("paused"))).toBe(false);
  });

  it("kevesebb mozgás: a nyomógörgő azonnal a helyén, de semmi nem forog", () => {
    let s = stepMotion(initialMotion(), input("playing", true), 1 / 60);
    expect(s.pinch).toBe(1);
    s = run(s, input("playing", true), 1);
    expect(s.rollerDeg).toBe(0);
    expect(s.pinchDeg).toBe(0);
    s = stepMotion(s, input("stopped", true), 1 / 60);
    expect(s.pinch).toBe(0);
  });
});
