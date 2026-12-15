import { describe, expect, it } from "vitest";
import type { PlayerMediaSnapshot } from "@/store/playerStore";
import type { SpectrumMessage } from "@/ws/protocol";
import { AnalogFeedModel, deriveAnalogMedia, FEED_TIMEOUT_MS, interpolatePosition } from "./analogFeed";
import { initialMotion, motionNeedsFrames, stepMotion, type AnalogMotionState } from "./analogMotion";
import { armAngleForRadius, grooveRadius, needleResting, TT, vuFraction, vuToFraction } from "./analogMath";

function media(over: Partial<PlayerMediaSnapshot> = {}): PlayerMediaSnapshot {
  return {
    available: false,
    live: false,
    app: "",
    title: "",
    artist: "",
    album: "",
    playing: false,
    position: 0,
    positionAtMs: 0,
    duration: 0,
    artId: "",
    fmt: null,
    can: { play: false, pause: false, previous: false, next: false, seek: false },
    ...over,
  };
}

/** A V1a élő méréséhez hasonló üzenet: bal −12, jobb −24 dBFS csúcsú szinusz. */
const SPEC_LR: SpectrumMessage = {
  type: "spectrum",
  peak: -13,
  peak_l: -13.01,
  peak_r: -25.01,
  rms_l: -16.01,
  rms_r: -28.01,
};

describe("AnalogFeedModel: spectrum → csatornánkénti szint", () => {
  it("a két csatorna külön érték", () => {
    const f = new AnalogFeedModel();
    f.ingestSpectrum(SPEC_LR, 1000);
    const lv = f.levelsAt(1010);
    expect(lv.fresh).toBe(true);
    expect(lv.perChannel).toBe(true);
    expect(lv.rmsL).toBeCloseTo(-16.01, 6);
    expect(lv.rmsR).toBeCloseTo(-28.01, 6);
    expect(lv.peakL).toBeCloseTo(-13.01, 6);
    expect(lv.peakR).toBeCloseTo(-25.01, 6);
  });

  it(`${FEED_TIMEOUT_MS} ms üzenet nélkül csend (szünet, csend: a motor nem küld spectrumot)`, () => {
    const f = new AnalogFeedModel();
    f.ingestSpectrum(SPEC_LR, 1000);
    expect(f.levelsAt(1000 + FEED_TIMEOUT_MS).fresh).toBe(true);
    const after = f.levelsAt(1000 + FEED_TIMEOUT_MS + 1);
    expect(after.fresh).toBe(false);
    expect(after.rmsL).toBe(-120);
    expect(after.rmsR).toBe(-120);
    // a csatornánkénti képesség megmarad (a felirat ne váltson „régebbi motorra”)
    expect(after.perChannel).toBe(true);
  });

  it("régebbi motor (nincs rms_l/rms_r): nincs csatornánkénti adat, a tűt semmi nem hajtja", () => {
    const f = new AnalogFeedModel();
    f.ingestSpectrum({ type: "spectrum", peak: -6 }, 0);
    const lv = f.levelsAt(5);
    expect(lv.perChannel).toBe(false);
    expect(lv.rmsL).toBe(-120);
    expect(lv.peak).toBe(-6);
    // a forgáshoz a közös csúcs elég
    expect(f.signalOn(5)).toBe(true);
  });

  it("hibás mezők (NaN, szöveg) az alsó határra esnek", () => {
    const f = new AnalogFeedModel();
    f.ingestSpectrum({ type: "spectrum", rms_l: Number.NaN, rms_r: -20, peak_l: "x" as unknown as number }, 0);
    const lv = f.levelsAt(1);
    expect(lv.perChannel).toBe(false);
    expect(lv.peakL).toBe(-120);
  });

  it("csúcsfény: −1 dBFS fölött 1,5 s-ig, csatornánként", () => {
    const f = new AnalogFeedModel();
    f.ingestSpectrum({ ...SPEC_LR, peak_l: -0.5 }, 0);
    expect(f.levelsAt(10).peakLampL).toBe(true);
    expect(f.levelsAt(10).peakLampR).toBe(false);
    expect(f.levelsAt(1499).peakLampL).toBe(true);
    expect(f.levelsAt(1501).peakLampL).toBe(false);
  });

  it("CLIP: csak peak >= 0 dBFS esetén aktiválódik, 1,5 s-ig tart, csatornánként külön", () => {
    const f = new AnalogFeedModel();
    f.ingestSpectrum({ ...SPEC_LR, peak_l: -0.01, peak_r: -0.5 }, 1000);
    expect(f.levelsAt(1010).clipL).toBe(false);
    expect(f.levelsAt(1010).clipR).toBe(false);

    f.ingestSpectrum({ ...SPEC_LR, peak_l: 0, peak_r: -0.1 }, 2000);
    expect(f.levelsAt(2010).clipL).toBe(true);
    expect(f.levelsAt(2010).clipR).toBe(false);
    expect(f.levelsAt(3499).clipL).toBe(true);
    expect(f.levelsAt(3501).clipL).toBe(false);
  });

  it("csúcstartás: 1,5 s-ig megtartja a csúcsot, utána ~28 dB/s-mal lecseng, és kézzel törölhető", () => {
    const f = new AnalogFeedModel();
    f.ingestSpectrum({ ...SPEC_LR, peak_l: -2, peak_r: -10 }, 1000);
    // 1,5 s-ig tartja a −2 és −10 dBFS csúcsot (kisebb csúcs nem írja felül)
    f.ingestSpectrum({ ...SPEC_LR, peak_l: -20, peak_r: -30 }, 1500);
    expect(f.levelsAt(2499).peakHoldL).toBeCloseTo(-2, 4);
    expect(f.levelsAt(2499).peakHoldR).toBeCloseTo(-10, 4);

    // 1,5 s + 1 s = 3500 ms: −2 − 28 = −30 dBFS (friss jel sincs már)
    expect(f.levelsAt(3500).peakHoldL).toBeCloseTo(-30, 1);
    expect(f.levelsAt(3500).peakHoldR).toBeCloseTo(-38, 1);

    // kézi törlés mindent nulláz
    f.ingestSpectrum({ ...SPEC_LR, peak_l: 0, peak_r: 0 }, 4000);
    expect(f.levelsAt(4010).clipL).toBe(true);
    f.clearPeakHold();
    const afterClear = f.levelsAt(4500); // >300 ms csend után
    expect(afterClear.clipL).toBe(false);
    expect(afterClear.clipR).toBe(false);
    expect(afterClear.peakHoldL).toBe(-120);
    expect(afterClear.peakHoldR).toBe(-120);
  });

  it("régi motor (perChannel === false): CLIP és csúcstartás nyugalomban marad", () => {
    const f = new AnalogFeedModel();
    f.ingestSpectrum({ type: "spectrum", peak: 0 }, 1000);
    const lv = f.levelsAt(1010);
    expect(lv.perChannel).toBe(false);
    expect(lv.clipL).toBe(false);
    expect(lv.clipR).toBe(false);
    expect(lv.peakHoldL).toBe(-120);
    expect(lv.peakHoldR).toBe(-120);
  });

  it("jel: −60 dBFS fölött szól, digitális csendnél (−120) nem", () => {
    const f = new AnalogFeedModel();
    f.ingestSpectrum({ type: "spectrum", peak: -90, rms_l: -120, rms_r: -120, peak_l: -120, peak_r: -120 }, 0);
    expect(f.signalOn(1)).toBe(false);
    f.ingestSpectrum(SPEC_LR, 2);
    expect(f.signalOn(3)).toBe(true);
    expect(f.signalOn(3 + FEED_TIMEOUT_MS + 1)).toBe(false);
  });
});

describe("deriveAnalogMedia: forrás, állapot, pozíció", () => {
  it("saját lejátszó (fmt van): pozíció a lejátszótól, interpolálva", () => {
    const m = media({ available: true, playing: true, position: 10, positionAtMs: 1000, duration: 100, fmt: { rate: 48000, bits: 16 } });
    const v = deriveAnalogMedia(m, 1500, true);
    expect(v.source).toBe("player");
    expect(v.state).toBe("playing");
    expect(v.positionFrom).toBe("player");
    expect(v.position).toBeCloseTo(10.5, 9);
    expect(v.progress).toBeCloseTo(0.105, 9);
    expect(v.spinFromSignal).toBe(false);
  });

  it("szünet: a pozíció nem fut tovább", () => {
    const m = media({ available: true, playing: false, position: 42, positionAtMs: 0, duration: 100, fmt: { rate: 44100 } });
    const v = deriveAnalogMedia(m, 60_000, false);
    expect(v.state).toBe("paused");
    expect(v.position).toBe(42);
  });

  it("más program médiamenettel, hosszal: a pozíciót a program jelenti", () => {
    const m = media({ available: true, playing: true, position: 30, positionAtMs: 0, duration: 200, app: "x" });
    const v = deriveAnalogMedia(m, 0, true);
    expect(v.source).toBe("program");
    expect(v.positionFrom).toBe("program");
  });

  it("más program hossz nélkül: nincs pozíció", () => {
    const v = deriveAnalogMedia(media({ available: true, playing: true, duration: 0 }), 0, true);
    expect(v.position).toBeNull();
    expect(v.progress).toBeNull();
    expect(v.positionFrom).toBeNull();
  });

  it("élő folyam: nincs hossza, akkor sem, ha a motor ad számot", () => {
    const v = deriveAnalogMedia(media({ available: true, live: true, playing: true, duration: 3600, fmt: { rate: 44100 } }), 0, true);
    expect(v.source).toBe("live");
    expect(v.progress).toBeNull();
  });

  it("rendszerhang médiamenet nélkül: a jelből forog", () => {
    const v = deriveAnalogMedia(media(), 0, true);
    expect(v.source).toBe("system");
    expect(v.state).toBe("playing");
    expect(v.spinFromSignal).toBe(true);
  });

  it("nem szól semmi", () => {
    const v = deriveAnalogMedia(media(), 0, false);
    expect(v.source).toBe("none");
    expect(v.state).toBe("stopped");
  });

  it("interpoláció: a hossznál megáll", () => {
    expect(interpolatePosition({ position: 99, positionAtMs: 0, playing: true, duration: 100 }, 5000)).toBe(100);
  });
});

describe("mozgás: a két tű külön mozog, és csendben visszaesik", () => {
  function run(f: AnalogFeedModel, m: PlayerMediaSnapshot, fromMs: number, toMs: number, s: AnalogMotionState) {
    let state = s;
    for (let t = fromMs; t < toMs; t += 1000 / 60) {
      const levels = f.levelsAt(t);
      const mv = deriveAnalogMedia(m, t, f.signalOn(t));
      state = stepMotion(state, { levels, media: mv, reducedMotion: false }, 1 / 60);
    }
    return state;
  }

  it("a VU-referencia (−18 / −14 / −12) a tű célját állítja: −16 dBFS RMS = +2 / −2 / −4 VU", () => {
    const f = new AnalogFeedModel();
    const m = media({ available: true, playing: true, duration: 100, fmt: { rate: 48000 } });
    const refs = [-18, -14, -12] as const;
    const st = refs.map(() => initialMotion());
    for (let t = 0; t < 1000; t += 1000 / 60) {
      f.ingestSpectrum(SPEC_LR, t);
      const levels = f.levelsAt(t);
      const mv = deriveAnalogMedia(m, t, f.signalOn(t));
      refs.forEach((ref, i) => {
        st[i] = stepMotion(st[i]!, { levels, media: mv, reducedMotion: false, vuRefDbfs: ref }, 1 / 60);
      });
    }
    refs.forEach((ref, i) => expect(st[i]!.needleL.x).toBeCloseTo(vuFraction(-16.01, ref), 2));
    // −18-nál a +2 VU a piros mezőben, −14-nél és −12-nél nem
    expect(st[0]!.needleL.x).toBeGreaterThan(vuToFraction(0));
    expect(st[1]!.needleL.x).toBeLessThan(vuToFraction(0));
    expect(st[2]!.needleL.x).toBeLessThan(st[1]!.needleL.x);
  });

  it("bal −16, jobb −28 dBFS RMS: a bal tű feljebb áll; 300 ms után mindkettő leesik", () => {
    const f = new AnalogFeedModel();
    const m = media({ available: true, playing: true, duration: 100, fmt: { rate: 48000 } });
    let s = initialMotion();
    // 1 s folyamatos üzenet (~60/s)
    for (let t = 0; t < 1000; t += 1000 / 60) {
      f.ingestSpectrum(SPEC_LR, t);
      s = run(f, m, t, t + 1000 / 60, s);
    }
    expect(s.needleL.x).toBeCloseTo(vuFraction(-16.01), 2);
    expect(s.needleR.x).toBeCloseTo(vuFraction(-28.01), 2);
    expect(s.needleL.x).toBeGreaterThan(s.needleR.x * 3);
    // alapérték: 0 VU = −14 dBFS RMS
    expect(s.needleL.x).toBeCloseTo(vuFraction(-16.01, -14), 2);

    // szünet: nem jön több üzenet
    const paused = media({ available: true, playing: false, position: 1, duration: 100, fmt: { rate: 48000 } });
    const at300 = run(f, paused, 1000, 1000 + FEED_TIMEOUT_MS, s);
    expect(at300.needleL.x).toBeGreaterThan(0.5); // 300 ms-ig még áll az utolsó szinten
    const fallen = run(f, paused, 1000 + FEED_TIMEOUT_MS, 1000 + FEED_TIMEOUT_MS + 2000, at300);
    expect(needleResting(fallen.needleL)).toBe(true);
    expect(needleResting(fallen.needleR)).toBe(true);
    expect(fallen.spin).toBe(0);
    // szünetben a kar a pozíción marad
    expect(fallen.armDeg).toBeCloseTo(armAngleForRadius(grooveRadius(0.01)), 1);
    const input = { levels: f.levelsAt(4000), media: deriveAnalogMedia(paused, 4000, false), reducedMotion: false };
    expect(motionNeedsFrames(fallen, input)).toBe(false);
  });

  it("szól: kell képkocka; álló gépnél a kar a támaszra áll és utána nem kell", () => {
    const f = new AnalogFeedModel();
    let s = initialMotion();
    const playing = media({ available: true, playing: true, duration: 100, fmt: { rate: 48000 } });
    const pIn = { levels: f.levelsAt(0), media: deriveAnalogMedia(playing, 0, false), reducedMotion: false };
    expect(motionNeedsFrames(s, pIn)).toBe(true);
    s = run(f, playing, 0, 2000, s);
    expect(s.spin).toBeGreaterThan(0.99);
    const stopped = media();
    s = run(f, stopped, 2000, 6000, s);
    expect(s.armDeg).toBe(TT.REST);
    const sIn = { levels: f.levelsAt(6000), media: deriveAnalogMedia(stopped, 6000, false), reducedMotion: false };
    expect(motionNeedsFrames(s, sIn)).toBe(false);
  });

  it("kevesebb mozgás: nincs forgás", () => {
    const f = new AnalogFeedModel();
    const playing = media({ available: true, playing: true, duration: 100, fmt: { rate: 48000 } });
    let s = initialMotion();
    for (let t = 0; t < 1000; t += 1000 / 60) {
      const mv = deriveAnalogMedia(playing, t, false);
      s = stepMotion(s, { levels: f.levelsAt(t), media: mv, reducedMotion: true }, 1 / 60);
    }
    expect(s.spin).toBe(0);
    expect(s.platterDeg).toBe(0);
  });
});
