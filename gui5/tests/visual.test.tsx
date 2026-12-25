// @vitest-environment jsdom
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { MAX_PEARLS, NoteDetector } from "@/dsp/visual/noteDetector";
import { VisualGlow } from "@/dsp/visual/glow";
import { paletteGradientCss, paletteInput, samplePaletteInto, samplePaletteRgb, VISUAL_PALETTES } from "@/dsp/visual/palettes";
import { PEARL_LABELS, pearlLabelPoint } from "@/dsp/visual/pearlsRenderer";
import { tubeLabelPoint } from "@/dsp/visual/tubeRenderer";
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
  DEFAULT_VISUAL_SETTINGS,
  loadVisualSettings,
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

  it("tengelyfeliratok: a cső alatt balról jobbra nő a frekvencia, a gyöngyöknél a hangos felül van", () => {
    const a = new Float32Array(3);
    const b = new Float32Array(3);
    for (const time of [0, 3, 9, 17]) {
      tubeLabelPoint(50, time, false, a);
      tubeLabelPoint(12000, time, false, b);
      expect(a[0]!).toBeLessThan(b[0]!);
      expect(a[1]!).toBeLessThan(0);
      pearlLabelPoint(PEARL_LABELS[0], time, 1, false, a);
      pearlLabelPoint(PEARL_LABELS[2], time, 1, false, b);
      expect(b[1]!).toBeGreaterThan(a[1]!);
    }
    // A felhő csak ide-oda fordul: a mély mindig a magastól balra marad
    for (let time = 0; time < 120; time += 1.7) {
      pearlLabelPoint(PEARL_LABELS[0], time, 1, false, a);
      pearlLabelPoint(PEARL_LABELS[1], time, 1, false, b);
      expect(a[0]!).toBeLessThan(b[0]!);
    }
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

  it("spectrumGate: a stereo: 1 kérés csak bekapcsolva megy ki és lemondáskor stereo: 0 lesz", () => {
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

    gate.setStereo(true);
    expect(sent[0]).toEqual({ type: "subscribe", spectrum: 1, fps: 60, stereo: 1 });

    gate.setStereo(false);
    expect(sent[1]).toEqual({ type: "subscribe", spectrum: 1, fps: 60, stereo: 0 });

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
    const spy = vi.spyOn(session, "setSpectrumStereoWanted");

    act(() => {
      root.render(<VisualStage />);
    });
    // Alap: Időcső -> nem kér sztereót
    expect(visualNeedsStereo("tube")).toBe(false);
    expect(spy).toHaveBeenLastCalledWith(false);

    // Átváltás Alagútra -> kér sztereót
    act(() => {
      useDspStore.getState().setVisualActive("tunnel");
    });
    expect(spy).toHaveBeenLastCalledWith(true);

    // Átváltás Gyöngyökre -> lemondja
    act(() => {
      useDspStore.getState().setVisualActive("pearls");
    });
    expect(spy).toHaveBeenLastCalledWith(false);

    // Átváltás Tölcsérre -> kér sztereót, majd unmount -> lemondja
    act(() => {
      useDspStore.getState().setVisualActive("funnel");
    });
    expect(spy).toHaveBeenLastCalledWith(true);

    act(() => {
      root.unmount();
    });
    expect(spy).toHaveBeenLastCalledWith(false);
  });

  it("tengelyfeliratok csak ott vannak, ahol jelentésük van: cső (Hz) és gyöngyök (mély, magas, hangos, régebbi)", () => {
    installMockThree();
    act(() => root.render(<VisualStage />));
    const labels = () => Array.from(host.querySelectorAll('[data-testid="visual-labels"] span')).map((e) => e.textContent);
    expect(labels()).toEqual(["50 Hz", "200 Hz", "1 kHz", "4 kHz", "12 kHz"]);
    act(() => useDspStore.getState().setVisualActive("pearls"));
    expect(labels()).toHaveLength(4);
    act(() => useDspStore.getState().setVisualActive("tunnel"));
    expect(labels()).toHaveLength(0);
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
