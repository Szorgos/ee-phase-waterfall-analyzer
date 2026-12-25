// @vitest-environment jsdom
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { MAX_PEARLS, NoteDetector } from "@/dsp/visual/noteDetector";
import { superSample, VisualGlow } from "@/dsp/visual/glow";
import { paletteGradientCss, paletteInput, samplePaletteInto, samplePaletteRgb, VISUAL_PALETTES } from "@/dsp/visual/palettes";
import { BeatEstimator, turnSecForBpm } from "@/dsp/visual/beat";
import { scaleLabels } from "@/dsp/visual/labels";
import { pearlLabelPoint } from "@/dsp/visual/pearlsRenderer";
import { stepsPerRing, tubeLabelPoint, tubeRadiusAt, TubeRenderer } from "@/dsp/visual/tubeRenderer";
import {
  buildVisualRemapTable,
  CalmBrightnessLimiter,
  fillRingSlice,
  LevelReference,
  peakTiltedLevel,
  processSpectrumBand,
  RING_COS,
  RING_POINTS,
  RING_U,
  VIS_BINS,
  VIS_FREQS,
  VisualHistoryRing,
} from "@/dsp/visual/spectrumAdapter";
import {
  clampView,
  DEFAULT_VISUAL_SETTINGS,
  DEFAULT_VISUAL_VIEWS,
  loadVisualSettings,
  sanitizeVisualSettings,
  STORAGE_VISUAL_SETTINGS,
  VISUAL_KINDS,
  visualNeedsStereo,
} from "@/dsp/visual/types";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { ProfileToolbar } from "@/views/sound/ProfileToolbar";
import { VisualStage } from "@/views/sound/VisualStage";
import * as session from "@/ws/session";
import { createSpectrumGate, silentSpectrum } from "@/ws/spectrumGate";

(globalThis as any).IS_REACT_ACT_ENVIRONMENT = true;

// ---------------------------------------------------------------------------
// 1. Tiszta számítási tesztek
// ---------------------------------------------------------------------------

describe("Látvány – tiszta számítás", () => {
  it("sávok átvétele: 160 warped sávból a 144 log sávra helyesen képezi le a csúcsot", () => {
    const srcLen = 160;
    const f0 = 10;
    const warpSpan = Math.log1p(24000 / f0);
    const band1k = Math.round((Math.log1p(1000 / f0) / warpSpan) * srcLen);
    const src = new Array<number>(srcLen).fill(0);
    src[band1k] = 0.85;

    const table = buildVisualRemapTable(srcLen, f0);
    const scratch = new Float32Array(VIS_BINS);
    const sm = new Float32Array(VIS_BINS);
    const out = new Float32Array(VIS_BINS);
    processSpectrumBand(src, table, scratch, sm, out, 0.84);

    let peakBin = 0;
    for (let i = 1; i < VIS_BINS; i++) if (out[i]! > out[peakBin]!) peakBin = i;
    const peakHz = VIS_FREQS[peakBin]!;
    expect(peakHz).toBeGreaterThan(800);
    expect(peakHz).toBeLessThan(1250);
    expect(out[peakBin]!).toBeGreaterThan(0.1);
  });

  it("előzmény és fordulat: a VisualHistoryRing időrendben tárol és interpolál", () => {
    const ring = new VisualHistoryRing(8, VIS_BINS);
    const m0 = new Float32Array(VIS_BINS).fill(0.2);
    const m1 = new Float32Array(VIS_BINS).fill(0.8);
    const z = new Float32Array(VIS_BINS);
    ring.push(m0, z, z);
    ring.push(m1, z, z);

    expect(ring.sampleChannel("mono", 0, 10)).toBeCloseTo(0.8, 4);
    expect(ring.sampleChannel("mono", 1, 10)).toBeCloseTo(0.2, 4);
    expect(ring.sampleChannel("mono", 0.5, 10)).toBeCloseTo(0.5, 4);
  });

  it("bal/jobb gyűrű: a bal csatorna a bal félre (x < 0), a jobb csatorna a jobb félre (x > 0) kerül", () => {
    const left = new Float32Array(VIS_BINS).fill(0.9);
    const right = new Float32Array(VIS_BINS).fill(0.0);
    const out = new Float32Array(RING_POINTS);
    fillRingSlice(left, 0, right, 0, out);

    let sumLeftSide = 0;
    let sumRightSide = 0;
    for (let i = 0; i < RING_POINTS; i++) {
      if (RING_COS[i]! < -0.1) sumLeftSide += out[i]!;
      else if (RING_COS[i]! > 0.1) sumRightSide += out[i]!;
    }
    expect(sumLeftSide).toBeGreaterThan(10);
    expect(sumRightSide).toBeCloseTo(0, 5);
  });

  it("hangfelismerés: helyi csúcs >= 7 dB növekedéssel, max 2/kocka, 0,3 mp cooldown, max 260 gyöngy", () => {
    const det = new NoteDetector();
    const quiet = new Float32Array(VIS_BINS).fill(0.25);
    const tube = new Float32Array(VIS_BINS).fill(0.2);

    // 4 nyugodt kocka az előzmény feltöltéséhez
    for (let k = 0; k < 4; k++) {
      expect(det.update(quiet, tube, k * 0.033)).toBe(0);
    }

    // 3 csúcs egyszerre (+20 dB ugrás): legfeljebb 2 gyöngy születhet egy képkockán
    const burst = new Float32Array(quiet);
    burst[20] = 0.72;
    burst[60] = 0.85;
    burst[100] = 0.78;
    const spawned = det.update(burst, tube, 0.2);
    expect(spawned).toBe(2);
    expect(det.aliveCount()).toBe(2);

    // Ugyanazok a már elindult hangok (60, 100) 0,1 mp múlva (< 0,3 mp): nem adhatnak új gyöngyöt
    const repeatTwo = new Float32Array(quiet);
    repeatTwo[60] = 0.85;
    repeatTwo[100] = 0.78;
    expect(det.update(repeatTwo, tube, 0.3)).toBe(0);

    // 260 gyöngy felső korlát ellenőrzése
    const detMax = new NoteDetector();
    for (let k = 0; k < 4; k++) detMax.update(quiet, tube, k * 0.033);
    for (let step = 0; step < 200; step++) {
      const t = 1 + step * 0.04;
      const b1 = 5 + ((step * 7) % 120);
      const b2 = 10 + ((step * 11) % 120);
      const frame = new Float32Array(quiet);
      frame[b1] = 0.85;
      frame[b2] = 0.82;
      detMax.update(frame, tube, t, 60);
    }
    expect(detMax.aliveCount()).toBeLessThanOrEqual(MAX_PEARLS);
  });

  it("színskálák: mind a 7 paletta érvényes 0..1 RGB-t és CSS színátmenetet ad", () => {
    expect(VISUAL_PALETTES).toHaveLength(7);
    for (const p of VISUAL_PALETTES) {
      const [r0, g0, b0] = samplePaletteRgb(p.id, 0);
      const [r1, g1, b1] = samplePaletteRgb(p.id, 1);
      for (const c of [r0, g0, b0, r1, g1, b1]) {
        expect(c).toBeGreaterThanOrEqual(0);
        expect(c).toBeLessThanOrEqual(1);
      }
      expect(paletteGradientCss(p.id)).toContain("linear-gradient");
    }
  });

  it("szivárvány: a hangmagasságot színezi, a többi színvilág a hangerőt; a gyűrű alul mély, felül magas", () => {
    expect(paletteInput("szivarvany", 0.9, 0.2)).toBe(0.2);
    expect(paletteInput("viz", 0.9, 0.2)).toBe(0.9);
    expect(RING_U[0]).toBe(0);
    expect(RING_U[VIS_BINS - 1]).toBe(1);
    expect(RING_U[VIS_BINS]).toBe(1);
    expect(RING_U[RING_POINTS - 1]).toBeCloseTo(0, 6);
    expect(DEFAULT_VISUAL_SETTINGS.palettes.pearls).toBe("szivarvany");
  });

  it("összeadódó fény: a színek lineárisak és nem vágódnak le", () => {
    const out = new Float32Array(3);
    const [r] = samplePaletteRgb("ezust", 1);
    samplePaletteInto("ezust", 1, out, 0, 3, true);
    expect(out[0]).toBeCloseTo(r * r * 3, 4);
    samplePaletteInto("ezust", 1, out, 0, 3);
    expect(out[0]).toBe(1);
  });

  it("szintillesztés: halk zenénél is teljes a látvány, a csendet nem nagyítja fel, a bal/jobb arány megmarad", () => {
    const table = buildVisualRemapTable(160, 10);
    const tone = (peak: number) => Array.from({ length: 160 }, (_, i) => Math.max(0, peak - Math.abs(i - 70) * 0.03));
    const max = (peak: number, ref: number) => {
      const out = new Float32Array(VIS_BINS);
      processSpectrumBand(tone(peak), table, new Float32Array(VIS_BINS), new Float32Array(VIS_BINS), out, 0.84, ref);
      return Math.max(...out);
    };
    const settle = (peak: number, sec: number) => {
      const ref = new LevelReference();
      let v = 0;
      for (let i = 0; i < sec * 30; i++) v = ref.step(peakTiltedLevel(tone(peak), table), 1 / 30);
      return v;
    };
    const loud = max(0.9, settle(0.9, 60));
    const quiet = max(0.65, settle(0.65, 60));
    expect(loud).toBeGreaterThan(0.6);
    expect(Math.abs(loud - quiet)).toBeLessThan(0.08);
    // -72 dBFS: a halk zaj nem nő teljes magasságúra
    expect(max(0.2, settle(0.2, 120))).toBeLessThan(0.1);
    // Ugyanahhoz a csúcsszinthez mérve a 9 dB-lel halkabb oldal kisebb marad
    expect(max(0.8, settle(0.9, 60))).toBeLessThan(loud - 0.1);
    // Hangos rész után a szint lassan ereszkedik: 1 mp alatt alig változik
    const ref = new LevelReference();
    for (let i = 0; i < 90; i++) ref.step(0.95, 1 / 30);
    const before = ref.step(0.95, 1 / 30);
    for (let i = 0; i < 30; i++) ref.step(0.6, 1 / 30);
    expect(before - ref.step(0.6, 1 / 30)).toBeLessThan(0.03);
  });

  it("skálafeliratok: a cső alatt balról jobbra nő a frekvencia, a gyöngyöknél a hangos felül, a régebbi hátrébb van", () => {
    const a = new Float32Array(3);
    const b = new Float32Array(3);
    const tube = DEFAULT_VISUAL_VIEWS.tube;
    tubeLabelPoint(50, tube, 1, 8, a);
    tubeLabelPoint(10000, tube, 1, 8, b);
    expect(a[0]!).toBeLessThan(b[0]!);
    // Vastagabb csőnél a felirat lejjebb kerül, nem lóg bele
    tubeLabelPoint(1000, tube, 0.8, 8, a);
    tubeLabelPoint(1000, tube, 2, 8, b);
    expect(b[1]!).toBeLessThan(a[1]! - 0.8);
    const list = scaleLabels("pearls");
    const at = (axis: string, value: number, out: Float32Array) =>
      pearlLabelPoint(list.find((l) => l.axis === axis && l.value === value)!, DEFAULT_VISUAL_VIEWS.pearls, 8, 1, out);
    at("freq", 50, a);
    at("freq", 10000, b);
    expect(a[0]!).toBeLessThan(b[0]!);
    at("level", -24, a);
    at("level", 0, b);
    expect(b[1]!).toBeGreaterThan(a[1]!);
    at("time", 0, a);
    at("time", 10, b);
    expect(b[2]!).toBeLessThan(a[2]!);
  });

  it("felirat csak ott van, ahol jelentése van, és számokból áll", () => {
    expect(scaleLabels("tunnel")).toHaveLength(0);
    expect(scaleLabels("funnel")).toHaveLength(0);
    expect(scaleLabels("tube").map((l) => l.text)).toEqual(["50 Hz", "100", "200", "500", "1k", "2k", "5k", "10k", "20k"]);
    expect(scaleLabels("pearls").map((l) => l.text)).toEqual(expect.arrayContaining(["0 dB", "\u221224", "0 s", "\u221210", "1k"]));
  });

  it("átmérő: a cső magja nő, a hang kitérése ugyanakkora marad", () => {
    const thin = tubeRadiusAt(0.5, 0, 0.8);
    const thick = tubeRadiusAt(0.5, 0, 2);
    expect(thick).toBeGreaterThan(thin + 1);
    expect(tubeRadiusAt(0.5, 1, 2) - thick).toBeCloseTo(tubeRadiusAt(0.5, 1, 0.8) - thin, 5);
  });

  it("nézet: hibás vagy túl nagy érték a határok közé kerül, a régi mentés az alapnézetet kapja", () => {
    expect(clampView("tube", { yaw: 9, pitch: NaN, zoom: 99 })).toEqual({ yaw: 1.4, pitch: 0, zoom: 2.2 });
    expect(clampView("tunnel", { yaw: -9, pitch: 9, zoom: 0 })).toEqual({ yaw: -0.6, pitch: 0.5, zoom: 0.6 });
    const old = sanitizeVisualSettings({ active: "tube", tubeTurnSec: 4 });
    expect(old.views).toEqual(DEFAULT_VISUAL_VIEWS);
    expect(old.turnByBeat).toBe(true);
    expect(sanitizeVisualSettings({ views: { pearls: { yaw: 0.5 } } }).views.pearls).toEqual({ ...DEFAULT_VISUAL_VIEWS.pearls, yaw: 0.5 });
  });

  it("ütem: 96 és 128 BPM-et felismeri, zajra és csendre nem ad értéket", () => {
    const run = (onset: (t: number, i: number) => number, sec = 16) => {
      const beat = new BeatEstimator();
      for (let i = 0; i < sec * 30; i++) beat.push(onset(i / 30, i), 30);
      return beat.bpm();
    };
    // Rövid ütések, köztük halkabb nyolcadok, mint egy dobnál
    const drum = (bpm: number) => (t: number) => {
      const p = (t * bpm) / 60;
      const near = (x: number) => Math.exp(-Math.pow((x - Math.round(x)) * (60 / bpm) * 30, 2));
      return near(p) + 0.3 * near(p * 2);
    };
    expect(Math.abs(run(drum(96)) - 96)).toBeLessThan(3);
    expect(Math.abs(run(drum(128)) - 128)).toBeLessThan(4);
    expect(run(() => 0)).toBe(0);
    let seed = 7;
    const noise = () => (seed = (seed * 16807) % 2147483647) / 2147483647;
    expect(run(noise)).toBe(0);
    // Egy-egy elakadás nem zavarja meg; ha viszont a gép tartósan túl ritkán rajzol, inkább nem ad értéket
    const beat = new BeatEstimator();
    const d120 = drum(120);
    let step = 0;
    const play = (n: number) => {
      for (let k = 0; k < n; k++) beat.push(d120(step++ / 30), 30);
    };
    play(300);
    beat.skip(5);
    step += 5;
    play(60);
    expect(Math.abs(beat.bpm() - 120)).toBeLessThan(5);
    for (let k = 0; k < 30; k++) {
      beat.skip(3);
      step += 3;
      play(4);
    }
    expect(beat.bpm()).toBe(0);
    // A fordulat mindig nyugodt marad
    for (let bpm = 60; bpm <= 180; bpm += 5) {
      expect(turnSecForBpm(bpm)).toBeGreaterThanOrEqual(8);
      expect(turnSecForBpm(bpm)).toBeLessThanOrEqual(16);
    }
  });

  it("sűrű zenénél is átlátható: tartósan legfeljebb 14 új gyöngy születik másodpercenként", () => {
    const det = new NoteDetector();
    const lv = new Float32Array(VIS_BINS);
    let born = 0;
    for (let i = 0; i < 300; i++) {
      for (let b = 0; b < VIS_BINS; b++) lv[b] = b % 8 === (i >> 2) % 8 ? 0.85 : 0.3;
      born += det.update(lv, lv, i / 30, 18);
    }
    expect(born).toBeGreaterThan(40);
    expect(born).toBeLessThanOrEqual(10 * 14 + 5);
  });

  it("élsimítás: kis képnél dupla felbontás, nagy kijelzőn a képpontszám korlátos", () => {
    expect(superSample(800, 500)).toBe(2);
    expect(superSample(3840, 2160)).toBe(1);
    const s = superSample(1920, 1080);
    expect(1920 * 1080 * s * s).toBeLessThan(4.3e6);
  });

  it("ragyogás: WebGL2 vagy lebegőpontos rajzcél nélkül nincs, a rajzolás a sima úton megy", () => {
    const three = { WebGLRenderTarget: class {}, ShaderMaterial: class {}, HalfFloatType: 1016 } as any;
    expect(VisualGlow.create({} as any, {}, [0, 0, 0])).toBeNull();
    expect(VisualGlow.create(three, { capabilities: { isWebGL2: false } }, [0, 0, 0])).toBeNull();
    expect(VisualGlow.create(three, { capabilities: { isWebGL2: true }, extensions: { get: () => null } }, [0, 0, 0])).toBeNull();
  });

  it("nyugalom: a CalmBrightnessLimiter megakadályozza a hirtelen fényerő-ugrásokat", () => {
    const calm = new CalmBrightnessLimiter();
    calm.reset(0.9);
    const next = calm.step(1.15, 1 / 60);
    expect(Math.abs(next - 0.9)).toBeLessThan(0.02);
  });

  it("spectrumGate: a részletes spektrum csak kérésre megy ki, lemondáskor a szokásos 160 sáv tér vissza", () => {
    const sent: unknown[] = [];
    const gate = createSpectrumGate({
      send: (m) => {
        sent.push(m);
        return true;
      },
      isHidden: () => false,
      onPaused: () => {},
    });
    gate.connected();
    expect(sent).toHaveLength(0);

    gate.setDetail({ stereo: true, bands: 320 });
    expect(sent[0]).toEqual({ type: "subscribe", spectrum: 1, fps: 60, stereo: 1, bands: 320 });
    gate.setDetail({ stereo: true, bands: 320 });
    expect(sent).toHaveLength(1);

    gate.setDetail(null);
    expect(sent[1]).toEqual({ type: "subscribe", spectrum: 1, fps: 60, stereo: 0, bands: 160 });

    const sil = silentSpectrum({ type: "spectrum", levels: [0.5], levels_l: [0.5], levels_r: [0.2] });
    expect(sil.levels_l).toEqual([]);
    expect(sil.levels_r).toEqual([]);
  });
});

// ---------------------------------------------------------------------------
// 2. Felületi és WebGL életciklus tesztek
// ---------------------------------------------------------------------------

function installMockThree() {
  const disposeSpy = vi.fn();
  const forceContextLossSpy = vi.fn();

  class MockBufferGeometry {
    attributes: Record<string, { array: Float32Array; needsUpdate: boolean }> = {};
    setAttribute(name: string, attr: { array: Float32Array; needsUpdate: boolean }) {
      this.attributes[name] = attr;
    }
    index: { array: Uint32Array; needsUpdate: boolean } | null = null;
    setIndex(attr: { array: Uint32Array; needsUpdate: boolean }) {
      this.index = attr;
    }
    setDrawRange() {}
    dispose() {}
  }
  class MockBufferAttribute {
    array: Float32Array;
    needsUpdate = false;
    constructor(array: Float32Array) {
      this.array = array;
    }
  }
  class MockMaterial {
    dispose() {}
  }
  class MockObject {
    visible = true;
    frustumCulled = false;
    position = { set: () => {} };
    add() {}
    remove() {}
  }
  class MockInstancedMesh extends MockObject {
    count = 0;
    instanceMatrix = { needsUpdate: false };
    instanceColor = { needsUpdate: false };
    setMatrixAt() {}
    setColorAt() {}
  }
  class MockCamera extends MockObject {
    fov = 42;
    aspect = 1.6;
    lookAt() {}
    updateProjectionMatrix() {}
  }
  class MockRenderer {
    setPixelRatio() {}
    setSize() {}
    render() {}
    dispose = disposeSpy;
    forceContextLoss = forceContextLossSpy;
  }

  (window as any).THREE = {
    DoubleSide: 2,
    Scene: class extends MockObject {
      background: unknown = null;
    },
    Group: MockObject,
    Object3D: MockObject,
    Color: class {
      setRGB() {}
    },
    PerspectiveCamera: MockCamera,
    WebGLRenderer: MockRenderer,
    PlaneGeometry: MockBufferGeometry,
    SphereGeometry: MockBufferGeometry,
    BufferGeometry: MockBufferGeometry,
    BufferAttribute: MockBufferAttribute,
    Float32BufferAttribute: MockBufferAttribute,
    MeshBasicMaterial: MockMaterial,
    MeshLambertMaterial: MockMaterial,
    MeshPhongMaterial: MockMaterial,
    LineBasicMaterial: MockMaterial,
    Mesh: MockObject,
    InstancedMesh: MockInstancedMesh,
    LineSegments: MockObject,
    AmbientLight: MockObject,
    DirectionalLight: MockObject,
    Vector3: class {
      set() {
        return this;
      }
    },
    Matrix4: class {
      elements = new Float32Array(16);
    },
  };

  return { disposeSpy, forceContextLossSpy };
}

describe("Látvány – felület, beállítások, sztereó kérés, WebGL elengedése", () => {
  let host: HTMLDivElement;
  let root: Root;

  beforeEach(() => {
    localStorage.clear();
    host = document.createElement("div");
    document.body.appendChild(host);
    root = createRoot(host);
    useAppStore.setState({ lang: "hu", connectionPhase: "connected", occluded: false });
    useDspStore.setState({
      hasEngineState: true,
      caps: ["spectrum_stereo"],
      stageMode: "curve",
      visual: { ...DEFAULT_VISUAL_SETTINGS, palettes: { ...DEFAULT_VISUAL_SETTINGS.palettes } },
    });
  });

  afterEach(() => {
    act(() => {
      root.unmount();
    });
    host.remove();
    delete (window as any).THREE;
    vi.restoreAllMocks();
  });

  it("fülváltás a ProfileToolbar-ban: Látvány fül aktív lesz", () => {
    act(() => {
      root.render(<ProfileToolbar />);
    });
    const btn = host.querySelector<HTMLButtonElement>('[data-testid="btn-stage-visual"]');
    expect(btn).not.toBeNull();
    act(() => {
      btn!.click();
    });
    expect(useDspStore.getState().stageMode).toBe("visual");
  });

  it("mind az öt látvány, színváltás és beállítások megmaradnak a localStorage-ban", () => {
    installMockThree();
    act(() => {
      root.render(<VisualStage />);
    });

    for (const kind of VISUAL_KINDS) {
      const btn = host.querySelector<HTMLButtonElement>(`[data-testid="btn-vis-kind-${kind}"]`);
      expect(btn).not.toBeNull();
      act(() => {
        btn!.click();
      });
      expect(useDspStore.getState().visual.active).toBe(kind);
    }

    // Látványonkénti színváltás: Időcső -> Alkony, Alagút marad Mélyvíz
    act(() => {
      useDspStore.getState().setVisualActive("tube");
      useDspStore.getState().setVisualPalette("tube", "alkony");
      useDspStore.getState().setVisualOption({ tunnelDirection: "away", tubeTurnSec: 9 });
    });

    const stored = loadVisualSettings();
    expect(stored.active).toBe("tube");
    expect(stored.palettes.tube).toBe("alkony");
    expect(stored.palettes.tunnel).toBe("viz");
    expect(stored.palettes.funnel).toBe("parazs");
    expect(stored.tunnelDirection).toBe("away");
    expect(stored.tubeTurnSec).toBe(9);
    expect(localStorage.getItem(STORAGE_VISUAL_SETTINGS)).toContain("alkony");
  });

  it("subscribe stereo csak az Alagút és Tölcsér látványnál megy ki, elhagyáskor megszűnik", () => {
    installMockThree();
    const spy = vi.spyOn(session, "setSpectrumDetail");

    act(() => {
      root.render(<VisualStage />);
    });
    // Alap: Időcső -> nem kér sztereót
    expect(visualNeedsStereo("tube")).toBe(false);
    expect(spy).toHaveBeenLastCalledWith({ stereo: false, bands: 320 });

    // Átváltás Alagútra -> kér sztereót
    act(() => {
      useDspStore.getState().setVisualActive("tunnel");
    });
    expect(spy).toHaveBeenLastCalledWith({ stereo: true, bands: 320 });

    // Átváltás Gyöngyökre -> lemondja
    act(() => {
      useDspStore.getState().setVisualActive("pearls");
    });
    expect(spy).toHaveBeenLastCalledWith({ stereo: false, bands: 320 });

    // Átváltás Tölcsérre -> kér sztereót, majd unmount -> lemondja
    act(() => {
      useDspStore.getState().setVisualActive("funnel");
    });
    expect(spy).toHaveBeenLastCalledWith({ stereo: true, bands: 320 });

    act(() => {
      root.unmount();
    });
    expect(spy).toHaveBeenLastCalledWith(null);
  });

  it("a kész dombok nem változnak: új hangnál a gyűrűk csak továbbfordulnak, a tartalmuk azonos marad", () => {
    installMockThree();
    const history = new VisualHistoryRing(640);
    const slice = new Float32Array(VIS_BINS);
    let seed = 11;
    const push = () => {
      // Gyorsan változó, rövid ütések: pont ez villogott korábban
      for (let b = 0; b < VIS_BINS; b++) {
        seed = (seed * 16807) % 2147483647;
        slice[b] = seed / 2147483647 > 0.8 ? 0.9 : 0.1;
      }
      history.push(slice, slice, slice);
    };
    for (let i = 0; i < 300; i++) push();
    const tube = new TubeRenderer((window as any).THREE, true);
    const frame = (phase = 0) => {
      tube.update({
        history,
        palette: "viz",
        turnSec: 12,
        view: { yaw: 0, pitch: 0, zoom: 1 },
        diameter: 1,
        length: 8,
        dimFactor: 1,
        calmGain: 1,
        hdr: true,
        lineGain: 1,
        stepsPerSec: 30,
        phase,
      });
      const pos = (tube as any).bodyPos as Float32Array;
      const ring = (m: number) =>
        Array.from({ length: 40 }, (_, k) => Math.hypot(pos[(m * VIS_BINS + 40 + k) * 3 + 1]!, pos[(m * VIS_BINS + 40 + k) * 3 + 2]!));
      const angle = (m: number) => Math.atan2(pos[(m * VIS_BINS + 60) * 3 + 1]!, pos[(m * VIS_BINS + 60) * 3 + 2]!);
      return { rings: Array.from({ length: 30 }, (_, m) => ring(m)), angle: angle(5) };
    };
    // A megvilágítás sem billenhet át egyik képről a másikra: a cső átlagos fénye alig változik
    const light = () => {
      const col = (tube as any).bodyCol as Float32Array;
      let sum = 0;
      for (let i = 10 * VIS_BINS * 3; i < 60 * VIS_BINS * 3; i++) sum += col[i]!;
      return sum;
    };
    const same = (a: number[], b: number[]) => a.forEach((x, i) => expect(x).toBeCloseTo(b[i]!, 5));
    expect(stepsPerRing(12)).toBe(3);
    let last = 0;
    for (let i = 0; i < 40; i++) {
      push();
      frame();
      if (last > 0) expect(Math.abs(light() / last - 1)).toBeLessThan(0.06);
      last = light();
    }
    while (history.total() % 3 !== 0) push();
    const before = frame();
    const moved = frame(0.5);
    for (let m = 1; m < 30; m++) same(moved.rings[m]!, before.rings[m]!);
    expect(moved.angle).toBeLessThan(before.angle);
    // Az él is a kész gyűrűk között mozog, nem az élő hangot követi: egy új szelet a tetején sem írja át a dombot
    slice.fill(1);
    history.push(slice, slice, slice);
    const loud = frame();
    // A korábbi szeletek szintje legfeljebb 0,9: a mostani 1,0 még nem látszhat
    expect(Math.max(...loud.rings[0]!)).toBeLessThan(tubeRadiusAt(0.5, 0.95, 1));
    for (let m = 1; m < 28; m++) same(loud.rings[m]!, before.rings[m]!);
    push();
    push();
    // Három új szelet = egy új gyűrű: minden korábbi eggyel hátrébb kerül, változatlanul
    const after = frame();
    for (let m = 1; m < 29; m++) same(after.rings[m + 1]!, before.rings[m]!);
  });

  it("forgatás: húzásra változik és mentődik, magától nem; a Nézet alaphelyzetbe gomb visszaállítja", () => {
    installMockThree();
    act(() => root.render(<VisualStage />));
    const canvas = host.querySelector<HTMLCanvasElement>('[data-testid="visual-canvas"]')!;
    const view = () => useDspStore.getState().visual.views.tube;
    expect(view()).toEqual(DEFAULT_VISUAL_VIEWS.tube);
    const ev = (type: string, x: number, y: number) => canvas.dispatchEvent(new MouseEvent(type, { clientX: x, clientY: y, button: 0, bubbles: true }));
    act(() => {
      ev("pointerdown", 100, 100);
      ev("pointermove", 160, 80);
    });
    expect(view()).toEqual(DEFAULT_VISUAL_VIEWS.tube); // húzás közben még nem ír a tárba
    act(() => void ev("pointerup", 160, 80));
    expect(view().yaw).toBeGreaterThan(DEFAULT_VISUAL_VIEWS.tube.yaw);
    expect(view().pitch).toBeGreaterThan(DEFAULT_VISUAL_VIEWS.tube.pitch);
    expect(loadVisualSettings().views.tube).toEqual(view());
    act(() => void canvas.dispatchEvent(new KeyboardEvent("keydown", { key: "Home", bubbles: true })));
    expect(view()).toEqual(DEFAULT_VISUAL_VIEWS.tube);
    act(() => void canvas.dispatchEvent(new KeyboardEvent("keydown", { key: "+", bubbles: true })));
    expect(view().zoom).toBeGreaterThan(1);
  });

  it("régi motor (spectrum_stereo nélkül) felirata csak Alagút/Tölcsérnél jelenik meg", () => {
    installMockThree();
    useDspStore.setState({ caps: [], hasEngineState: true });

    act(() => {
      root.render(<VisualStage />);
    });
    // Időcső: nem jelenik meg
    expect(host.querySelector('[data-testid="visual-mono-fallback"]')).toBeNull();

    // Alagút: megjelenik
    act(() => {
      useDspStore.getState().setVisualActive("tunnel");
    });
    expect(host.querySelector('[data-testid="visual-mono-fallback"]')).not.toBeNull();

    // Ha a motor támogatja a spectrum_stereo-t: eltűnik
    act(() => {
      useDspStore.setState({ caps: ["spectrum_stereo"] });
    });
    expect(host.querySelector('[data-testid="visual-mono-fallback"]')).toBeNull();
  });

  it("csökkentett mozgás jelzése és WebGL elengedése unmountkor (dispose + forceContextLoss)", () => {
    const { disposeSpy, forceContextLossSpy } = installMockThree();
    const origMatchMedia = window.matchMedia;
    window.matchMedia = vi.fn().mockImplementation((q: string) => ({
      matches: q.includes("prefers-reduced-motion"),
      media: q,
      addEventListener: () => {},
      removeEventListener: () => {},
    })) as any;

    try {
      act(() => {
        root.render(<VisualStage />);
      });
      const stage = host.querySelector('[data-testid="visual-stage"]');
      expect(stage?.getAttribute("data-reduced-motion")).toBe("true");

      act(() => {
        root.unmount();
      });
      expect(disposeSpy).toHaveBeenCalled();
      expect(forceContextLossSpy).toHaveBeenCalled();
    } finally {
      window.matchMedia = origMatchMedia;
    }
  });
});
