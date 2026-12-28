import { useCallback, useEffect, useRef, useState } from "react";
import { Popover } from "@base-ui/react/popover";
import { ArrowDown, ArrowUp, Maximize2, RotateCcw, SlidersHorizontal } from "lucide-react";
import { formatFreqTick, FS_MAX_HZ, makeFreqAxis, type FreqRangeId } from "@/dsp/freqAxis";
import { loadLocalThree, type ThreeRuntime } from "@/dsp/threeLoader";
import { translate } from "@/i18n";
import { sliderReset } from "@/components/sliderReset";
import { useAppStore } from "@/store/appStore";
import { DEFAULT_WF_FADE, bassBandsMinPhase, liveEqMode, useDspStore, type WfCameraView } from "@/store/dspStore";
import type { SpectrumMessage } from "@/ws/protocol";
import { getLastSpectrum, subscribeSpectrum } from "@/ws/session";
import { StageFullscreen } from "./StageFullscreen";

const FREQ_BINS = 160;
const PLANE_WIDTH = 76;
const PLANE_DEPTH = 60;
const WF_MAX_H = 8.5;
const WF_SCALE_H = 30;
const WF_FIT_MARGIN_X = 28;
const WF_FIT_MARGIN_TOP = 2;
const WF_KEYSTONE_MIN = -6;
const WF_KEYSTONE_MAX = 12;
const WF_EDGE_START = 0.82;
const WF_EDGE_DROP = 3.8;
const WF_STEP_MS = 1000 / 60;
const WF_FRAME_FULL_MS = 1000 / 60;
const WF_FRAME_ECO_MS = 1000 / 30;
const WF_IDLE_AFTER_MS = 11000;
const WF_COLLAPSE_MS = 420;
const WF_REBUILD_MS = 760;
const WF_STAGGER = 0.5;

const HEAT_STOPS: ReadonlyArray<readonly [number, number, number, number]> = [
  [0.0, 0.043, 0.078, 0.149],
  [0.18, 0.106, 0.122, 0.369],
  [0.28, 0.231, 0.184, 0.62],
  [0.36, 0.145, 0.388, 0.922],
  [0.44, 0.071, 0.643, 0.851],
  [0.52, 0.173, 0.812, 0.722],
  [0.6, 0.557, 0.886, 0.478],
  [0.68, 0.957, 0.827, 0.369],
  [0.76, 0.961, 0.604, 0.29],
  [0.86, 0.941, 0.396, 0.435],
  [1.0, 1.0, 0.788, 0.816],
];

const CAMERA_VIEWS: Record<WfCameraView, { pos: [number, number, number]; look: [number, number, number] }> = {
  iso: { pos: [0, 22.6, 58], look: [0, 0, -4] },
  side: { pos: [-38, 18, 10], look: [0, 0, -8] },
  top: { pos: [0, 48, -4], look: [0, 0, -5] },
};

const WF_LEVELS = {
  1: { view: "2d" as const, ms: WF_FRAME_ECO_MS, scale: 1, max: 2 },
  2: { view: "3d" as const, ms: WF_FRAME_ECO_MS, scale: 0.75, max: 2 },
  3: { view: "3d" as const, ms: WF_FRAME_FULL_MS, scale: 1, max: 2 },
  4: { view: "3d" as const, ms: WF_FRAME_FULL_MS, scale: 2, max: 3 },
};

/**
 * Szintenkénti maximális belső rajzoló képpontszám, hogy nagy kijelzőn (2560×1440, 3840×2160)
 * a WebGL / 2D puffer ne nőjön korlátlanul.
 */
const WF_MAX_PIXELS: Record<1 | 2 | 3 | 4, number> = {
  1: 2560 * 1440,
  2: 1920 * 1080,
  3: 2560 * 1440,
  4: 3840 * 2160,
};

/**
 * A vízesés belső felbontásának pixelaránya: követi a szint skáláját és felső korlátját (`WF_LEVELS`),
 * nagy kijelzőn pedig a szint maximális képpontszámánál megáll.
 */
export function wfRenderPixelRatio(w: number, h: number, dpr: number, level: 1 | 2 | 3 | 4): number {
  const L = WF_LEVELS[level];
  const base = Math.min(Math.max(1, dpr) * L.scale, L.max);
  const area = w * h;
  if (!(area > 0)) return base;
  const cap = Math.sqrt(WF_MAX_PIXELS[level] / area);
  return Math.max(0.25, Math.min(base, cap));
}

/**
 * Előre kiszámított spektrum-leképezési tábla a vízesés `FREQ_BINS` oszlopához:
 * tartományváltáskor vagy bemeneti tengelyváltáskor számolódik ki, képkockánként nulla allokációval.
 */
interface WfRemapTable {
  key: string;
  i0: Uint16Array;
  i1: Uint16Array;
  /** Súly a felső indexre (0..1); negatív érték esetén a cél-bin 0 (pl. 10 Hz alatt régi log motornál). */
  w1: Float32Array;
}

/**
 * P16 (a tulajdonos döntése, 2026-12-24: „A vízesés mindig legyen 0-24Khz között, ne a másik nézet beállításaival
 * változzon”): az élő vízesés tengelye mindig 0 Hz – 24 kHz, 2D és 3D fokozaton is. A Görbe nézet „Frekvenciatartomány”
 * választója (eqFreqRange) erre nem hat. A tengelyfeliratok, a kurzor, a sávok és az EQ-görbe vetülete mind ezt használja.
 */
export const WF_FREQ_RANGE: FreqRangeId = "0-24k";

function buildWfRemapTable(
  range: FreqRangeId,
  srcLen: number,
  srcF0: number | undefined,
  prev: WfRemapTable | null
): WfRemapTable {
  const key = `${range}|${srcLen}|${srcF0 ?? "log"}`;
  if (prev && prev.key === key) return prev;
  const i0 = prev?.i0 ?? new Uint16Array(FREQ_BINS);
  const i1 = prev?.i1 ?? new Uint16Array(FREQ_BINS);
  const w1 = prev?.w1 ?? new Float32Array(FREQ_BINS);
  const axis = makeFreqAxis(range);
  const hasWarp = typeof srcF0 === "number" && srcF0 > 0;
  const warpSpan = hasWarp ? Math.log1p(FS_MAX_HZ / srcF0!) : 1;
  const logMin = Math.log10(10);
  const logSpan = Math.log10(FS_MAX_HZ) - logMin;

  for (let b = 0; b < FREQ_BINS; b++) {
    const f = axis.toF((b + 0.5) / FREQ_BINS);
    if (!hasWarp && f < 10) {
      i0[b] = 0;
      i1[b] = 0;
      w1[b] = -1;
      continue;
    }
    const uSrc = hasWarp
      ? Math.log1p(Math.min(FS_MAX_HZ, Math.max(0, f)) / srcF0!) / warpSpan
      : (Math.log10(Math.min(FS_MAX_HZ, f)) - logMin) / logSpan;
    const pos = Math.max(0, uSrc * srcLen - 0.5);
    const lo = Math.min(srcLen - 1, Math.floor(pos));
    const hi = Math.min(srcLen - 1, lo + 1);
    i0[b] = lo;
    i1[b] = hi;
    w1[b] = Math.max(0, Math.min(1, pos - lo));
  }
  return { key, i0, i1, w1 };
}

function applyWfRemap(levels: readonly number[], table: WfRemapTable, out: Float32Array): void {
  const { i0, i1, w1 } = table;
  for (let b = 0; b < FREQ_BINS; b++) {
    const w = w1[b]!;
    if (w < 0) {
      out[b] = 0;
    } else {
      const a = levels[i0[b]!] ?? 0;
      const c = levels[i1[b]!] ?? 0;
      const v = a + (c - a) * w;
      out[b] = v < 0 ? 0 : v > 1 ? 1 : v;
    }
  }
}

function wfRowEdgeProfile(normZ: number, flowUp: boolean) {
  const nz = Math.max(0, Math.min(1, normZ));
  const zLinear = -PLANE_DEPTH / 2 + PLANE_DEPTH * nz;
  if (flowUp || nz <= WF_EDGE_START) {
    return { z: zLinear, yDrop: 0, ampScale: 1, bgBlend: 0 };
  }
  const u = (nz - WF_EDGE_START) / (1 - WF_EDGE_START);
  const u2 = u * u;
  const edgeFrac = WF_EDGE_START + (1 - WF_EDGE_START) * Math.sin((u * Math.PI) / 2);
  return {
    z: -PLANE_DEPTH / 2 + PLANE_DEPTH * edgeFrac,
    yDrop: -WF_EDGE_DROP * u2,
    ampScale: 1 - 0.72 * u2,
    bgBlend: 0.88 * u2,
  };
}

function getHeatmapColor(val: number, fadeFactor: number): [number, number, number] {
  const v = Math.max(0, Math.min(1, val));
  let i = 1;
  while (i < HEAT_STOPS.length - 1 && v > HEAT_STOPS[i]![0]) i++;
  const a = HEAT_STOPS[i - 1]!;
  const c = HEAT_STOPS[i]!;
  const k = (v - a[0]) / (c[0] - a[0]);
  let r = a[1] + (c[1] - a[1]) * k;
  let g = a[2] + (c[2] - a[2]) * k;
  let b = a[3] + (c[3] - a[3]) * k;
  if (fadeFactor < 0.999) {
    const gray = 0.299 * r + 0.587 * g + 0.114 * b;
    r = gray + (r - gray) * fadeFactor;
    g = gray + (g - gray) * fadeFactor;
    b = gray + (b - gray) * fadeFactor;
  }
  return [r, g, b];
}

function formatFreqStat(f: number): string {
  if (!(f > 0)) return "";
  if (f >= 1000) return `${(Math.round(f / 100) / 10).toFixed(1)}k`;
  if (f < 10) return `${f.toFixed(1)}Hz`;
  return `${Math.round(f)}Hz`;
}

/**
 * 3D vízesés és 2D spektrum nézet (F-023, F-024, F-025).
 * - Kizárólag helyi three.min.js-t használ (CDN tiltva).
 * - Szigorú R5: üresjáratban (csend + lecsengett háló), elrejtve, kikapcsolva vagy
 *   takart ablakban NEM futtat requestAnimationFrame ciklust.
 * - Unmountkor minden WebGL/Three.js erőforrást felszabadít.
 */
export function WaterfallCanvas() {
  const wfCanvasRef = useRef<HTMLCanvasElement | null>(null);
  const spec2dRef = useRef<HTMLCanvasElement | null>(null);
  const scaleCanvasRef = useRef<HTMLCanvasElement | null>(null);
  const rangeBarRef = useRef<HTMLDivElement | null>(null);
  const markLoRef = useRef<HTMLDivElement | null>(null);
  const markHiRef = useRef<HTMLDivElement | null>(null);
  const statMinRef = useRef<HTMLSpanElement | null>(null);
  const statMaxRef = useRef<HTMLSpanElement | null>(null);

  const [webglAvailable, setWebglAvailable] = useState(true);
  const [threeLoaded, setThreeLoaded] = useState(Boolean(typeof window !== "undefined" && window.THREE));
  const [fullscreen, setFullscreen] = useState(false);
  const fsBtnRef = useRef<HTMLButtonElement | null>(null);
  const fullscreenRef = useRef(false);
  fullscreenRef.current = fullscreen;

  // Teljes képernyőre váltáskor és kilépéskor az előzmény és a legutóbbi spektrum megmarad
  const preservedRef = useRef<{
    waterfallData: Float32Array[];
    lastRawSpec: SpectrumMessage | null;
    liveTime: number;
    lastSignal: number;
    fsHist10s: Array<{ t: number; loFreq: number; hiFreq: number }>;
    fsRange: { lo: number | null; hi: number | null; loHold: number; hiHold: number; last: number };
  } | null>(null);

  useEffect(() => () => {
    preservedRef.current = null;
  }, []);

  const lang = useAppStore((s) => s.lang);
  const theme = useAppStore((s) => s.resolvedTheme);
  const occluded = useAppStore((s) => s.occluded);
  const wsConnected = useAppStore((s) => s.connectionPhase === "connected");

  const wfOn = useDspStore((s) => s.wfOn);
  const wfLevel = useDspStore((s) => s.wfLevel);
  const wfFlowUp = useDspStore((s) => s.wfFlowUp);
  const wfTimeSteps = useDspStore((s) => s.wfTimeSteps);
  const wfCamera = useDspStore((s) => s.wfCamera);
  const wfKeystone = useDspStore((s) => s.wfKeystone);
  const wfFade = useDspStore((s) => s.wfFade);
  // A ténylegesen futó mód: a „Legjobb minőség” alatt SPM, a késési korlát lelépésekor IIR (akkor nincs előcsengés)
  const eqMode = useDspStore(liveEqMode);
  const bassMinPhase = useDspStore(bassBandsMinPhase);
  const eqOn = useDspStore((s) => s.modules.eq);
  const setWfOption = useDspStore((s) => s.setWfOption);

  const t = useCallback((key: string, vars?: Record<string, string | number>) => translate(lang, key, vars), [lang]);
  const effectiveLevel = webglAvailable ? wfLevel : 1;
  const is2d = effectiveLevel === 1;

  const openFullscreen = useCallback(() => {
    if (useDspStore.getState().wfOn) setFullscreen(true);
  }, []);

  const closeFullscreen = useCallback(() => {
    setFullscreen(false);
    fsBtnRef.current?.focus();
  }, []);

  // Ha a vizualizáció kikapcsolódik, a teljes képernyős réteg is bezárul
  useEffect(() => {
    if (!wfOn && fullscreen) setFullscreen(false);
  }, [wfOn, fullscreen]);

  // F11 és a natív ablak aether-fullscreen-enter eseménye (csak rendes nézetben, bekapcsolt vízesésnél)
  useEffect(() => {
    if (fullscreen || !wfOn) return;
    const onKeyDown = (e: KeyboardEvent) => {
      if (e.key === "F11") {
        e.preventDefault();
        openFullscreen();
      }
    };
    window.addEventListener("keydown", onKeyDown);
    window.addEventListener("aether-fullscreen-enter", openFullscreen);
    return () => {
      window.removeEventListener("keydown", onKeyDown);
      window.removeEventListener("aether-fullscreen-enter", openFullscreen);
    };
  }, [fullscreen, wfOn, openFullscreen]);

  // Imperatív render-motor referencia (React state-en kívül, hogy 60 fps-nél ne legyen re-render)
  const engineRef = useRef<{
    THREE: ThreeRuntime | null;
    renderer: any;
    scene: any;
    camera: any;
    geometry: any;
    mesh: any;
    wireMesh: any;
    grid: any;
    skirt: any;
    skirtGeo: any;
    waterfallData: Float32Array[];
    rafId: number | null;
    lastDraw: number;
    lastStep: number;
    lastSignal: number;
    wakeUntil: number;
    flat: boolean;
    liveLevels: Float32Array | null;
    lastRawSpec: SpectrumMessage | null;
    remap: WfRemapTable | null;
    resampledBuf: Float32Array;
    sliceBuf: Float32Array;
    liveTime: number;
    flowUpActual: boolean;
    flowTarget: boolean;
    flowAnim: { start: number; swapped: boolean } | null;
    lastEdgeUp: boolean;
    scaleKey: string;
    fsGeom: { w: number; h: number; edgeY: number; x0: number; x1: number } | null;
    fsRange: { lo: number | null; hi: number | null; loHold: number; hiHold: number; last: number };
    fsLoRecent: Array<{ t: number; lo: number }>;
    fsHist10s: Array<{ t: number; loFreq: number; hiFreq: number }>;
    wake: (ms?: number) => void;
    syncConfig: () => void;
  } | null>(null);

  // Helyi Three.js betöltése
  useEffect(() => {
    let alive = true;
    if (window.THREE) {
      setThreeLoaded(true);
      return;
    }
    loadLocalThree().then((T) => {
      if (!alive) return;
      if (T) {
        setThreeLoaded(true);
      } else {
        setWebglAvailable(false);
      }
    });
    return () => {
      alive = false;
    };
  }, []);

  // Fő Three.js + 2D + R5 ciklus életciklus
  useEffect(() => {
    const wfCanvas = wfCanvasRef.current;
    if (!wfCanvas) return;

    const THREE = window.THREE ?? null;
    let renderer: any = null;
    let scene: any = null;
    let camera: any = null;
    let skirtGeo: any = null;
    let skirt: any = null;

    const getIsLight = () => {
      const th = useAppStore.getState().resolvedTheme;
      return th.endsWith("-light");
    };

    const getSurfaceBg = () => {
      const cs = getComputedStyle(document.documentElement);
      return cs.getPropertyValue("--surface-0").trim() || (getIsLight() ? "#f1f5f9" : "#0c0f13");
    };

    if (THREE) {
      try {
        renderer = new THREE.WebGLRenderer({ canvas: wfCanvas, antialias: true });
        scene = new THREE.Scene();
        scene.background = new THREE.Color(getSurfaceBg());
        const w0 = Math.max(1, wfCanvas.clientWidth || 640);
        const h0 = Math.max(1, wfCanvas.clientHeight || 320);
        camera = new THREE.PerspectiveCamera(38, w0 / h0, 0.1, 1000);
        renderer.setSize(w0, h0, false);

        // Függöny az első sor alatt
        skirtGeo = new THREE.BufferGeometry();
        const idx: number[] = [];
        for (let c = 0; c < FREQ_BINS - 1; c++) {
          idx.push(2 * c, 2 * c + 1, 2 * c + 2, 2 * c + 2, 2 * c + 1, 2 * c + 3);
        }
        skirtGeo.setIndex(idx);
        skirtGeo.setAttribute("position", new THREE.BufferAttribute(new Float32Array(FREQ_BINS * 6), 3));
        skirtGeo.setAttribute("color", new THREE.BufferAttribute(new Float32Array(FREQ_BINS * 6), 3));
        skirt = new THREE.Mesh(
          skirtGeo,
          new THREE.MeshBasicMaterial({ vertexColors: true, side: THREE.DoubleSide })
        );
        skirt.frustumCulled = false;
        scene.add(skirt);
        setWebglAvailable(true);
      } catch {
        renderer = null;
        setWebglAvailable(false);
      }
    } else if (threeLoaded) {
      setWebglAvailable(false);
    }

    const st0 = useDspStore.getState();
    const eng = {
      THREE,
      renderer,
      scene,
      camera,
      geometry: null as any,
      mesh: null as any,
      wireMesh: null as any,
      grid: null as any,
      skirt,
      skirtGeo,
      waterfallData: [] as Float32Array[],
      rafId: null as number | null,
      lastDraw: 0,
      lastStep: 0,
      lastSignal: 0,
      wakeUntil: performance.now() + 1800,
      flat: false,
      liveLevels: null as Float32Array | null,
      lastRawSpec: null as SpectrumMessage | null,
      remap: null as WfRemapTable | null,
      resampledBuf: new Float32Array(FREQ_BINS),
      sliceBuf: new Float32Array(FREQ_BINS),
      liveTime: 0,
      flowUpActual: st0.wfFlowUp,
      flowTarget: st0.wfFlowUp,
      flowAnim: null as { start: number; swapped: boolean } | null,
      lastEdgeUp: st0.wfFlowUp,
      scaleKey: "",
      fsGeom: null as { w: number; h: number; edgeY: number; x0: number; x1: number } | null,
      fsRange: { lo: null as number | null, hi: null as number | null, loHold: 0, hiHold: 0, last: 0 },
      fsLoRecent: [] as Array<{ t: number; lo: number }>,
      fsHist10s: [] as Array<{ t: number; loFreq: number; hiFreq: number }>,
      wake: (_ms?: number) => {},
      syncConfig: () => {},
    };
    engineRef.current = eng;

    const keystoneBack = () => Math.pow(2, useDspStore.getState().wfKeystone / 6);
    const keystoneAt = (z: number) =>
      1 + (keystoneBack() - 1) * Math.max(0, Math.min(1, (PLANE_DEPTH / 2 - z) / PLANE_DEPTH));

    const wireOpacity = () => {
      const base = getIsLight() ? 0.35 : 0.22;
      if (!eng.renderer) return base;
      const ref = Math.min(window.devicePixelRatio || 1, 2);
      return Math.min(0.9, (base * eng.renderer.getPixelRatio()) / ref);
    };

    const keystoneMesh = () => {
      if (!eng.geometry) return;
      const slices = useDspStore.getState().wfTimeSteps;
      const pos = eng.geometry.attributes.position.array as Float32Array;
      const denom = Math.max(1, slices - 1);
      for (let r = 0; r < slices; r++) {
        const edge = wfRowEdgeProfile(r / denom, eng.flowUpActual);
        const k = keystoneAt(edge.z);
        for (let c = 0; c < FREQ_BINS; c++) {
          const i = (r * FREQ_BINS + c) * 3;
          pos[i] = (-PLANE_WIDTH / 2 + (PLANE_WIDTH * c) / (FREQ_BINS - 1)) * k;
          pos[i + 2] = edge.z;
        }
      }
      eng.geometry.attributes.position.needsUpdate = true;
    };

    const buildGrid = () => {
      if (!THREE || !eng.scene) return;
      if (eng.grid) {
        eng.scene.remove(eng.grid);
        eng.grid.geometry.dispose();
        eng.grid.material.dispose();
      }
      const pts: number[] = [];
      const cols: number[] = [];
      const isLight = getIsLight();
      const cs = getComputedStyle(document.documentElement);
      const lineCol = cs.getPropertyValue("--border-strong").trim();
      const subCol = cs.getPropertyValue("--border").trim();
      const cMain = lineCol ? new THREE.Color(lineCol) : new THREE.Color(isLight ? 0x94a3b8 : 0x2b3d50);
      const cSub = subCol ? new THREE.Color(subCol) : new THREE.Color(isLight ? 0xcbd5e1 : 0x16212d);
      const add = (x1: number, z1: number, x2: number, z2: number, c: any) => {
        pts.push(x1 * keystoneAt(z1), -0.05, z1, x2 * keystoneAt(z2), -0.05, z2);
        cols.push(c.r, c.g, c.b, c.r, c.g, c.b);
      };
      for (let i = 0; i <= 12; i++) {
        const x = -PLANE_WIDTH / 2 + (PLANE_WIDTH * i) / 12;
        add(x, PLANE_DEPTH / 2, x, -PLANE_DEPTH / 2, i === 6 ? cMain : cSub);
      }
      for (let j = 0; j <= 10; j++) {
        const z = PLANE_DEPTH / 2 - (PLANE_DEPTH * j) / 10;
        add(-PLANE_WIDTH / 2, z, PLANE_WIDTH / 2, z, j === 5 ? cMain : cSub);
      }
      const g = new THREE.BufferGeometry();
      g.setAttribute("position", new THREE.Float32BufferAttribute(pts, 3));
      g.setAttribute("color", new THREE.Float32BufferAttribute(cols, 3));
      eng.grid = new THREE.LineSegments(g, new THREE.LineBasicMaterial({ vertexColors: true }));
      eng.grid.frustumCulled = false;
      eng.scene.add(eng.grid);
    };

    const fitCamera = () => {
      if (!THREE || !eng.camera || !wfCanvas) return;
      const w = wfCanvas.clientWidth;
      const h = wfCanvas.clientHeight;
      if (!(w > 0 && h > 0)) return;
      const camId = useDspStore.getState().wfCamera;
      const vCfg = CAMERA_VIEWS[camId];
      eng.camera.position.set(...vCfg.pos);
      eng.camera.lookAt(...vCfg.look);
      eng.camera.aspect = w / h;
      eng.camera.updateProjectionMatrix();
      eng.camera.updateMatrixWorld();
      if (camId === "side") return;
      const v = new THREE.Vector3();
      const kb = keystoneBack();
      const hw = PLANE_WIDTH / 2;
      const hd = PLANE_DEPTH / 2;
      let maxX = 0;
      let maxY = -Infinity;
      for (const [x, y, z] of [
        [hw, 0, hd],
        [hw, WF_MAX_H, hd],
        [hw * kb, 0, -hd],
        [hw * kb, WF_MAX_H, -hd],
      ] as const) {
        v.set(x, y, z).project(eng.camera);
        maxX = Math.max(maxX, Math.abs(v.x));
        maxY = Math.max(maxY, v.y);
      }
      const frontY = v.set(0, 0, hd).project(eng.camera).y;
      const targetY = 1 - (2 * (h - WF_SCALE_H)) / h;
      const sx = (1 - (2 * WF_FIT_MARGIN_X) / w) / Math.max(1e-6, maxX);
      const sy = (1 - (2 * WF_FIT_MARGIN_TOP) / h - targetY) / Math.max(1e-6, maxY - frontY);
      const scX = Math.max(0.05, sx);
      const scY = Math.max(0.05, sy);
      eng.camera.projectionMatrix.premultiply(
        new THREE.Matrix4().set(scX, 0, 0, 0, 0, scY, 0, targetY - scY * frontY, 0, 0, 1, 0, 0, 0, 0, 1)
      );
      eng.camera.projectionMatrixInverse.copy(eng.camera.projectionMatrix).invert();
    };

    const rebuildMesh = () => {
      const slices = useDspStore.getState().wfTimeSteps;
      const saved = preservedRef.current;
      if (saved && saved.waterfallData.length === slices) {
        eng.waterfallData = saved.waterfallData;
        preservedRef.current = { ...saved, waterfallData: [] };
      } else {
        eng.waterfallData = [];
        for (let i = 0; i < slices; i++) eng.waterfallData.push(new Float32Array(FREQ_BINS));
      }

      if (!THREE || !eng.scene) return;
      if (eng.mesh) {
        eng.scene.remove(eng.mesh);
        eng.mesh.material.dispose();
      }
      if (eng.wireMesh) {
        eng.scene.remove(eng.wireMesh);
        eng.wireMesh.material.dispose();
      }
      if (eng.geometry) eng.geometry.dispose();

      eng.geometry = new THREE.PlaneGeometry(PLANE_WIDTH, PLANE_DEPTH, FREQ_BINS - 1, slices - 1);
      eng.geometry.rotateX(-Math.PI / 2);
      const count = eng.geometry.attributes.position.count as number;
      eng.geometry.setAttribute("color", new THREE.BufferAttribute(new Float32Array(count * 3), 3));

      const isLight = getIsLight();
      const wireLineCol = getComputedStyle(document.documentElement).getPropertyValue("--border-strong").trim();
      const mat = new THREE.MeshBasicMaterial({ vertexColors: true, side: THREE.DoubleSide });
      const wireMat = new THREE.MeshBasicMaterial({
        color: wireLineCol ? new THREE.Color(wireLineCol) : isLight ? 0x94a3b8 : 0x1f2c3a,
        wireframe: true,
        transparent: true,
        opacity: wireOpacity(),
      });
      eng.mesh = new THREE.Mesh(eng.geometry, mat);
      eng.wireMesh = new THREE.Mesh(eng.geometry, wireMat);
      eng.mesh.frustumCulled = false;
      eng.wireMesh.frustumCulled = false;
      eng.scene.add(eng.mesh);
      eng.scene.add(eng.wireMesh);
      keystoneMesh();
    };

    const currentAxis = () => makeFreqAxis(WF_FREQ_RANGE);
    const freqToAxis = (f: number) => currentAxis().toU(f);
    const bandFreq = (b: number) => currentAxis().toF((b + 0.5) / FREQ_BINS);

    const fsVec = THREE ? new THREE.Vector3() : null;
    const freqScreenX = (freq: number, w: number, h: number, edgeY: number): number => {
      if (!fsVec || !eng.camera) return freqToAxis(freq) * w;
      const frac = Math.max(0, Math.min(1, (freqToAxis(freq) * FREQ_BINS - 0.5) / (FREQ_BINS - 1)));
      const x3 = -PLANE_WIDTH / 2 + PLANE_WIDTH * frac;
      const proj = (z: number) => {
        fsVec.set(x3 * keystoneAt(z), 0, z).project(eng.camera);
        return { x: ((fsVec.x + 1) / 2) * w, y: ((1 - fsVec.y) / 2) * h };
      };
      let p = proj(PLANE_DEPTH / 2);
      if (p.y > edgeY) {
        let lo = -PLANE_DEPTH / 2;
        let hi = PLANE_DEPTH / 2;
        for (let i = 0; i < 20; i++) {
          const mid = (lo + hi) / 2;
          if (proj(mid).y > edgeY) hi = mid;
          else lo = mid;
        }
        p = proj(lo);
      }
      return p.x;
    };

    const drawFreqScale = (force: boolean) => {
      const sc = scaleCanvasRef.current;
      if (!sc || !wfCanvas) return;
      const ctx = sc.getContext("2d");
      if (!ctx) return;
      const st = useDspStore.getState();
      const axis = makeFreqAxis(WF_FREQ_RANGE);
      const w = wfCanvas.clientWidth;
      const h = wfCanvas.clientHeight;
      const dpr = wfRenderPixelRatio(w, h, window.devicePixelRatio || 1, 1);
      const th = useAppStore.getState().resolvedTheme;
      const key = `${w}x${h}|${st.wfCamera}|${dpr}|${st.wfKeystone}|${th}|${WF_FREQ_RANGE}`;
      if (!force && key === eng.scaleKey) return;
      eng.scaleKey = key;

      if (w <= 0 || h <= 0 || st.wfCamera === "side" || !eng.renderer || st.wfLevel === 1) {
        sc.style.display = "none";
        eng.fsGeom = null;
        return;
      }
      sc.style.display = "block";
      sc.width = Math.round(w * dpr);
      sc.height = Math.round(WF_SCALE_H * dpr);
      ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
      ctx.clearRect(0, 0, w, WF_SCALE_H);

      eng.camera?.updateMatrixWorld();
      const edgeY = h - WF_SCALE_H;
      const x0 = freqScreenX(axis.fMin, w, h, edgeY);
      const x1 = freqScreenX(axis.fMax, w, h, edgeY);
      const baseY = 9.5;
      eng.fsGeom = { w, h, edgeY, x0, x1 };

      const grad = ctx.createLinearGradient(x0, 0, x1, 0);
      grad.addColorStop(0, "#6FB7FF");
      grad.addColorStop(0.35, "#4FD1C5");
      grad.addColorStop(0.7, "#8FE3DB");
      grad.addColorStop(0.88, "#E3B66B");
      grad.addColorStop(1, "#F2A65A");
      ctx.globalAlpha = 0.55;
      ctx.strokeStyle = grad;
      ctx.lineWidth = 1.5;
      ctx.beginPath();
      ctx.moveTo(x0, baseY);
      ctx.lineTo(x1, baseY);
      ctx.stroke();
      ctx.globalAlpha = 1;

      const isLight = getIsLight();
      ctx.strokeStyle = isLight ? "rgba(100, 116, 139, 0.45)" : "rgba(127, 146, 166, 0.40)";
      ctx.lineWidth = 1;
      let lastMinorX = -999;
      for (const f of axis.minorTicks) {
        const x = Math.round(freqScreenX(f, w, h, edgeY)) + 0.5;
        if (x - lastMinorX < 4) continue;
        lastMinorX = x;
        ctx.beginPath();
        ctx.moveTo(x, baseY - 2);
        ctx.lineTo(x, baseY + 2);
        ctx.stroke();
      }

      ctx.textAlign = "center";
      ctx.textBaseline = "top";
      const placed: Array<{ l: number; r: number }> = [];
      for (const f of axis.majorTicks) {
        const xr = freqScreenX(f, w, h, edgeY);
        const x = Math.round(xr) + 0.5;
        ctx.strokeStyle = isLight ? "rgba(51, 65, 85, 0.85)" : "rgba(163, 179, 194, 0.75)";
        ctx.beginPath();
        ctx.moveTo(x, baseY - 4);
        ctx.lineTo(x, baseY + 3);
        ctx.stroke();
        ctx.font = "600 10.5px sans-serif";
        const label = formatFreqTick(f);
        const tw = ctx.measureText(label).width;
        const tx = Math.min(w - tw / 2 - 2, Math.max(tw / 2 + 2, xr));
        const l = tx - tw / 2 - 5;
        const r = tx + tw / 2 + 5;
        if (placed.some((p) => l < p.r && r > p.l)) continue;
        ctx.fillStyle = isLight ? "#334155" : "#A3B3C2";
        ctx.fillText(label, tx, baseY + 5);
        placed.push({ l, r });
      }
      ctx.fillStyle = isLight ? "#64748B" : "rgba(185, 184, 181, 0.55)";
      ctx.textAlign = "left";
      ctx.font = "10px sans-serif";
      // A bal alsó „min …” adat kb. 75 képpontig ér: csak akkor írjuk ki, ha elfér mellette
      if (x0 > 104) ctx.fillText("Hz", Math.max(4, x0 - 28), baseY + 5);
    };

    const updateFreqRangeDom = (levels: Float32Array | null, now: number, w2d: number) => {
      const dt = eng.fsRange.last ? Math.min(0.2, (now - eng.fsRange.last) / 1000) : 0;
      eng.fsRange.last = now;
      let lo = -1;
      let hi = -1;
      if (levels && levels.length > 0) {
        let mx = 0;
        for (let i = 0; i < levels.length; i++) mx = Math.max(mx, levels[i]!);
        const thr = Math.max(33 / 90, mx - 30 / 90);
        if (mx > 24 / 90) {
          for (let i = 0; i < levels.length; i++) {
            if (levels[i]! >= thr && lo < 0) lo = i;
            if (levels[i]! >= thr) hi = i;
          }
          const scale = FREQ_BINS / levels.length;
          lo *= scale;
          hi *= scale;
        }
      }
      eng.fsLoRecent.push({ t: now, lo });
      while (eng.fsLoRecent.length > 0 && now - eng.fsLoRecent[0]!.t > 300) eng.fsLoRecent.shift();
      if (lo >= 0) {
        const los = eng.fsLoRecent
          .filter((e) => e.lo >= 0)
          .map((e) => e.lo)
          .sort((a, b) => a - b);
        lo = los[Math.floor(los.length * 0.7)] ?? lo;
        if (eng.fsRange.lo === null || lo <= eng.fsRange.lo) {
          eng.fsRange.lo = lo;
          eng.fsRange.loHold = now + 200;
        }
        if (eng.fsRange.hi === null || hi >= eng.fsRange.hi) {
          eng.fsRange.hi = hi;
          eng.fsRange.hiHold = now + 200;
        }
        eng.fsHist10s.push({ t: now, loFreq: bandFreq(lo), hiFreq: bandFreq(hi) });
      }
      while (eng.fsHist10s.length > 0 && now - eng.fsHist10s[0]!.t > 10000) eng.fsHist10s.shift();
      if (eng.fsRange.lo !== null && now > eng.fsRange.loHold && lo >= 0 && eng.fsRange.lo < lo) {
        eng.fsRange.lo = Math.min(lo, eng.fsRange.lo + 100 * dt);
      }
      if (eng.fsRange.hi !== null && now > eng.fsRange.hiHold && hi >= 0 && eng.fsRange.hi > hi) {
        eng.fsRange.hi = Math.max(hi, eng.fsRange.hi - 100 * dt);
      }

      const in2d = w2d > 0;
      const g = in2d ? { w: w2d, h: 0, edgeY: 0, x0: 0, x1: w2d } : eng.fsGeom;
      const has = Boolean(g && eng.fsRange.lo !== null && eng.fsRange.hi !== null);

      if (rangeBarRef.current && markLoRef.current && markHiRef.current) {
        rangeBarRef.current.style.display = has ? "block" : "none";
        markLoRef.current.style.display = has ? "block" : "none";
        markHiRef.current.style.display = has ? "block" : "none";
        if (has && g && eng.fsRange.lo !== null && eng.fsRange.hi !== null) {
          const xOf = in2d
            ? (f: number) => freqToAxis(f) * g.w
            : (f: number) => freqScreenX(f, g.w, g.h, g.edgeY);
          const xl = xOf(bandFreq(eng.fsRange.lo));
          const xh = xOf(bandFreq(eng.fsRange.hi));
          // A sáv alapja a teljes skálaszélesség, ezt nyújtjuk a [xl, xh] szakaszra. Egy 1 px-es alapot nem lehet
          // nyújtani: Windowson 125/150%-os nagyításnál a böngésző az 1 px-t egész eszközképpontra kerekíti, és a
          // nyújtás ezt a hibát felnagyítja (125%-on a sáv a valódi hossz ~80%-áig ért).
          const span = Math.max(1, xh - xl) / Math.max(1, g.w);
          rangeBarRef.current.style.transform = `translateX(${xl.toFixed(2)}px) scaleX(${span.toFixed(5)})`;
          markLoRef.current.style.transform = `translateX(${Math.round(xl)}px)`;
          markHiRef.current.style.transform = `translateX(${Math.round(xh)}px)`;
        }
      }

      if (statMinRef.current && statMaxRef.current) {
        if (eng.fsHist10s.length === 0) {
          statMinRef.current.textContent = "";
          statMaxRef.current.textContent = "";
        } else {
          const los = eng.fsHist10s.map((x) => x.loFreq).sort((a, b) => a - b);
          const min10s = los[Math.floor(los.length * 0.05)] ?? los[0]!;
          let max10s = 0;
          for (const item of eng.fsHist10s) if (item.hiFreq > max10s) max10s = item.hiFreq;
          const curLang = useAppStore.getState().lang;
          statMinRef.current.textContent = `${translate(curLang, "scale.min")} ${formatFreqStat(min10s)}`;
          statMaxRef.current.textContent = `${translate(curLang, "scale.max")} ${formatFreqStat(max10s)}`;
        }
      }
    };

    const drawSpec2d = (levels: Float32Array | null) => {
      const c2 = spec2dRef.current;
      if (!c2) return;
      const ctx = c2.getContext("2d");
      if (!ctx) return;
      const w = c2.clientWidth;
      const h = c2.clientHeight;
      if (!(w > 0 && h > 0)) return;
      const dpr = wfRenderPixelRatio(w, h, window.devicePixelRatio || 1, 1);
      const pw = Math.round(w * dpr);
      const ph = Math.round(h * dpr);
      if (c2.width !== pw || c2.height !== ph) {
        c2.width = pw;
        c2.height = ph;
      }
      ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
      ctx.clearRect(0, 0, w, h);

      const cs = getComputedStyle(document.documentElement);
      const bg = cs.getPropertyValue("--surface-0").trim() || "#0c0f13";
      const accent = cs.getPropertyValue("--accent-text").trim() || "#60a5fa";
      const inkSubtle = cs.getPropertyValue("--ink-subtle").trim() || "#8b98ab";
      const mono = cs.getPropertyValue("--font-mono").trim() || "monospace";
      const axis = currentAxis();

      ctx.fillStyle = bg;
      ctx.fillRect(0, 0, w, h);

      const top = 12;
      const bottom = h - 24;
      const plotH = Math.max(10, bottom - top);
      const xOf = (f: number) => axis.toU(f) * w;

      // Mellékrács
      ctx.lineWidth = 1;
      ctx.strokeStyle = "rgba(128, 128, 128, 0.12)";
      let lastMinorX = -999;
      for (const f of axis.minorTicks) {
        const x = Math.round(xOf(f)) + 0.5;
        if (x - lastMinorX < 5) continue;
        lastMinorX = x;
        ctx.beginPath();
        ctx.moveTo(x, top);
        ctx.lineTo(x, bottom);
        ctx.stroke();
      }

      // Főrács + ütközésmentes feliratok
      ctx.strokeStyle = "rgba(128, 128, 128, 0.24)";
      ctx.fillStyle = inkSubtle;
      ctx.font = `10px ${mono}`;
      ctx.textAlign = "center";
      const placed: Array<{ l: number; r: number }> = [];
      for (const f of axis.majorTicks) {
        const xr = xOf(f);
        const x = Math.round(xr) + 0.5;
        ctx.beginPath();
        ctx.moveTo(x, top);
        ctx.lineTo(x, bottom);
        ctx.stroke();
        const label = formatFreqTick(f);
        const tw = ctx.measureText(label).width;
        const tx = Math.min(w - tw / 2 - 2, Math.max(tw / 2 + 2, xr));
        const l = tx - tw / 2 - 4;
        const r = tx + tw / 2 + 4;
        if (!placed.some((p) => l < p.r && r > p.l)) {
          ctx.fillText(label, tx, h - 6);
          placed.push({ l, r });
        }
      }
      ctx.beginPath();
      ctx.moveTo(0, bottom + 0.5);
      ctx.lineTo(w, bottom + 0.5);
      ctx.stroke();

      if (!levels || levels.length === 0) return;
      ctx.beginPath();
      ctx.moveTo(0, bottom);
      for (let b = 0; b < FREQ_BINS; b++) {
        const v = Math.max(0, Math.min(1, levels[b] ?? 0));
        ctx.lineTo(xOf(bandFreq(b)), bottom - v * plotH);
      }
      ctx.lineTo(w, bottom);
      ctx.closePath();
      ctx.fillStyle = accent;
      ctx.globalAlpha = 0.24;
      ctx.fill();
      ctx.globalAlpha = 1;
      ctx.strokeStyle = accent;
      ctx.lineWidth = 1.6;
      ctx.stroke();
    };

    const updateSkirt = () => {
      if (!eng.skirt || !eng.geometry) return;
      eng.skirt.visible = eng.flowUpActual;
      if (!eng.flowUpActual) return;
      const slices = useDspStore.getState().wfTimeSteps;
      const mp = eng.geometry.attributes.position.array as Float32Array;
      const mc = eng.geometry.attributes.color.array as Float32Array;
      const sp = eng.skirtGeo.attributes.position.array as Float32Array;
      const sc = eng.skirtGeo.attributes.color.array as Float32Array;
      const base = (slices - 1) * FREQ_BINS * 3;
      for (let c = 0; c < FREQ_BINS; c++) {
        const m = base + c * 3;
        const tIdx = c * 6;
        sp[tIdx] = sp[tIdx + 3] = mp[m]!;
        sp[tIdx + 1] = mp[m + 1]!;
        sp[tIdx + 4] = -0.05;
        sp[tIdx + 2] = sp[tIdx + 5] = mp[m + 2]!;
        for (let k = 0; k < 3; k++) {
          sc[tIdx + k] = mc[m + k]! * 0.8;
          sc[tIdx + 3 + k] = mc[m + k]! * 0.18;
        }
      }
      eng.skirtGeo.attributes.position.needsUpdate = true;
      eng.skirtGeo.attributes.color.needsUpdate = true;
    };

    const flowRowFactor = (r: number, slices: number, now: number): number => {
      const a = eng.flowAnim;
      if (!a) return 1;
      const age = (eng.flowUpActual ? slices - 1 - r : r) / Math.max(1, slices - 1);
      const dt = now - a.start;
      if (dt < WF_COLLAPSE_MS) {
        const tau = Math.max(0, Math.min(1, (dt / WF_COLLAPSE_MS - (1 - age) * WF_STAGGER) / (1 - WF_STAGGER)));
        return 1 - tau * tau;
      }
      const tau = Math.max(
        0,
        Math.min(1, ((dt - WF_COLLAPSE_MS) / WF_REBUILD_MS - age * WF_STAGGER) / (1 - WF_STAGGER))
      );
      const c1 = 1.70158;
      const c3 = c1 + 1;
      return tau <= 0 ? 0 : 1 + c3 * Math.pow(tau - 1, 3) + c1 * Math.pow(tau - 1, 2);
    };

    const canAnimate = (): boolean => {
      const appSt = useAppStore.getState();
      const dspSt = useDspStore.getState();
      if (!dspSt.wfOn) return false;
      if (document.hidden || appSt.occluded) return false;
      return true;
    };

    const isAsleep = (now: number): boolean => {
      const fresh = Boolean(eng.liveLevels && eng.liveLevels.length > 0 && now - eng.liveTime < 450);
      if (fresh) {
        eng.lastSignal = now;
        return false;
      }
      if (now < eng.wakeUntil || eng.flowAnim) return false;
      return eng.flat && now - eng.lastSignal > WF_IDLE_AFTER_MS;
    };

    const drawFrame = (now: number) => {
      const st = useDspStore.getState();
      const lvl = eng.renderer ? st.wfLevel : 1;
      const fresh = Boolean(eng.liveLevels && eng.liveLevels.length > 0 && now - eng.liveTime < 450);

      if (lvl === 1) {
        const c2 = spec2dRef.current;
        updateFreqRangeDom(fresh ? eng.liveLevels : null, now, c2?.clientWidth ?? 0);
        drawSpec2d(fresh ? eng.liveLevels : null);
        eng.flat = !fresh;
        return;
      }

      drawFreqScale(false);
      updateFreqRangeDom(fresh ? eng.liveLevels : null, now, 0);
      if (!eng.renderer || !eng.geometry) {
        eng.flat = !fresh;
        return;
      }

      if (!eng.lastStep) eng.lastStep = now - WF_STEP_MS;
      let steps = Math.floor((now - eng.lastStep) / WF_STEP_MS);
      if (steps <= 0) {
        eng.renderer.render(eng.scene, eng.camera);
        return;
      }
      if (steps > 6) {
        steps = 6;
        eng.lastStep = now;
      } else {
        eng.lastStep += steps * WF_STEP_MS;
      }

      // Képkockánkénti allokáció nélkül: újrahasznált `sliceBuf`
      const slice = eng.sliceBuf;
      if (fresh && eng.liveLevels) {
        slice.set(eng.liveLevels);
      } else {
        slice.fill(0);
      }

      const slices = st.wfTimeSteps;
      while (eng.waterfallData.length < slices) eng.waterfallData.push(new Float32Array(FREQ_BINS));
      if (eng.waterfallData.length > slices) eng.waterfallData.length = slices;

      for (let s = 0; s < steps; s++) {
        const prev = eng.waterfallData[0]!;
        const row = eng.waterfallData.pop()!;
        for (let f = 0; f < FREQ_BINS; f++) {
          row[f] = Math.max(slice[f]!, prev[f]! * 0.88);
        }
        eng.waterfallData.unshift(row);
      }

      // Folyásirány animáció frissítése
      if (eng.flowAnim) {
        const dt = now - eng.flowAnim.start;
        if (!eng.flowAnim.swapped && dt >= WF_COLLAPSE_MS) {
          eng.flowAnim.swapped = true;
          eng.flowUpActual = eng.flowTarget;
        }
        if (dt >= WF_COLLAPSE_MS + WF_REBUILD_MS) {
          eng.flowAnim = eng.flowUpActual !== eng.flowTarget ? { start: now, swapped: false } : null;
        }
      }
      if (eng.lastEdgeUp !== eng.flowUpActual) {
        eng.lastEdgeUp = eng.flowUpActual;
        keystoneMesh();
      }

      const pos = eng.geometry.attributes.position.array as Float32Array;
      const col = eng.geometry.attributes.color.array as Float32Array;
      const bg = eng.scene.background;
      const fadeFactor = Math.max(0, Math.min(1, st.wfFade / 100));
      const denom = Math.max(1, slices - 1);
      let peak = 0;

      for (let z = 0; z < slices; z++) {
        const src = eng.flowUpActual ? slices - 1 - z : z;
        const sData = eng.waterfallData[src]!;
        const fz = flowRowFactor(z, slices, now);
        const edge = wfRowEdgeProfile(z / denom, eng.flowUpActual);
        for (let x = 0; x < FREQ_BINS; x++) {
          const idx = z * FREQ_BINS + x;
          const y = sData[x]! * fz;
          if (y > peak) peak = y;
          pos[idx * 3 + 1] = y * edge.ampScale * WF_MAX_H + edge.yDrop * fz;
          const rgb = getHeatmapColor(Math.min(1, y * edge.ampScale), fadeFactor);
          if (edge.bgBlend > 0 && bg) {
            col[idx * 3] = rgb[0] + (bg.r - rgb[0]) * edge.bgBlend;
            col[idx * 3 + 1] = rgb[1] + (bg.g - rgb[1]) * edge.bgBlend;
            col[idx * 3 + 2] = rgb[2] + (bg.b - rgb[2]) * edge.bgBlend;
          } else {
            col[idx * 3] = rgb[0];
            col[idx * 3 + 1] = rgb[1];
            col[idx * 3 + 2] = rgb[2];
          }
        }
      }

      eng.geometry.attributes.position.needsUpdate = true;
      eng.geometry.attributes.color.needsUpdate = true;
      updateSkirt();
      eng.renderer.render(eng.scene, eng.camera);
      eng.flat = !fresh && peak < 0.003;
    };

    const stopLoop = () => {
      if (eng.rafId !== null) {
        window.cancelAnimationFrame(eng.rafId);
        eng.rafId = null;
      }
    };

    const tick = (now: number) => {
      eng.rafId = null;
      if (!canAnimate()) return;
      if (isAsleep(now)) return; // R5: ténylegesen megáll a rAF ciklus üresjáratban!

      const st = useDspStore.getState();
      const lvlCfg = WF_LEVELS[eng.renderer ? st.wfLevel : 1];
      const reducedMotion = window.matchMedia?.("(prefers-reduced-motion: reduce)").matches;
      const baseInterval = reducedMotion ? WF_FRAME_ECO_MS : lvlCfg.ms;
      const interval = document.hasFocus() ? baseInterval : Math.max(baseInterval, WF_FRAME_ECO_MS);

      if (!eng.lastDraw || now - eng.lastDraw >= interval - 2) {
        eng.lastDraw = now;
        drawFrame(now);
      }

      if (canAnimate() && !isAsleep(performance.now())) {
        eng.rafId = window.requestAnimationFrame(tick);
      }
    };

    const wake = (ms = 1500) => {
      eng.wakeUntil = Math.max(eng.wakeUntil, performance.now() + ms);
      if (eng.rafId === null && canAnimate()) {
        eng.rafId = window.requestAnimationFrame(tick);
      }
    };
    eng.wake = wake;

    const resizeRenderer = () => {
      if (!eng.renderer || !wfCanvas) return;
      const w = wfCanvas.clientWidth;
      const h = wfCanvas.clientHeight;
      if (w > 0 && h > 0) {
        const st = useDspStore.getState();
        eng.renderer.setPixelRatio(wfRenderPixelRatio(w, h, window.devicePixelRatio || 1, st.wfLevel));
        eng.renderer.setSize(w, h, false);
        if (eng.wireMesh?.material) eng.wireMesh.material.opacity = wireOpacity();
        fitCamera();
        drawFreqScale(true);
      }
    };

    const syncConfig = () => {
      const st = useDspStore.getState();
      if (eng.scene && THREE) {
        eng.scene.background = new THREE.Color(getSurfaceBg());
      }
      if (eng.waterfallData.length !== st.wfTimeSteps || !eng.geometry) {
        rebuildMesh();
      }
      if (st.wfFlowUp !== eng.flowTarget) {
        eng.flowTarget = st.wfFlowUp;
        if (!eng.flowAnim) eng.flowAnim = { start: performance.now(), swapped: false };
      }
      // Tartományváltáskor az előre kiszámított leképezési tábla frissül (zéró képkockánkénti allokáció)
      if (eng.lastRawSpec && Array.isArray(eng.lastRawSpec.levels) && eng.lastRawSpec.levels.length > 0) {
        eng.remap = buildWfRemapTable(WF_FREQ_RANGE, eng.lastRawSpec.levels.length, eng.lastRawSpec.f0, eng.remap);
        applyWfRemap(eng.lastRawSpec.levels, eng.remap, eng.resampledBuf);
        eng.liveLevels = eng.resampledBuf;
      }
      keystoneMesh();
      buildGrid();
      resizeRenderer();
      eng.lastDraw = 0;
      if (st.wfOn) wake(1600);
      else stopLoop();
    };
    eng.syncConfig = syncConfig;

    // Első felépítés + megőrzött állapot visszaállítása (teljes képernyő váltáskor)
    const savedInit = preservedRef.current;
    if (savedInit) {
      eng.lastSignal = savedInit.lastSignal;
      eng.fsHist10s = savedInit.fsHist10s;
      eng.fsRange = savedInit.fsRange;
    }
    rebuildMesh();
    buildGrid();
    resizeRenderer();

    // Feliratkozás az élő spektrumra (előre számolt táblával, képkockánkénti memóriafoglalás nélkül)
    const ingestSpec = (m: SpectrumMessage) => {
      if (Array.isArray(m.levels) && m.levels.length > 0) {
        eng.lastRawSpec = m;
        eng.remap = buildWfRemapTable(WF_FREQ_RANGE, m.levels.length, m.f0, eng.remap);
        applyWfRemap(m.levels, eng.remap, eng.resampledBuf);
        eng.liveLevels = eng.resampledBuf;
        eng.liveTime = performance.now();
        eng.lastSignal = eng.liveTime;
        wake(600);
      }
    };
    const last = getLastSpectrum() ?? savedInit?.lastRawSpec ?? null;
    if (last) {
      ingestSpec(last);
      if (savedInit && !getLastSpectrum()) {
        eng.liveTime = savedInit.liveTime;
      }
    }
    const unsubSpec = subscribeSpectrum(ingestSpec);

    const onVis = () => {
      if (document.hidden) {
        stopLoop();
        eng.lastDraw = 0;
        eng.lastStep = 0;
      } else {
        resizeRenderer();
        wake(1500);
      }
    };
    document.addEventListener("visibilitychange", onVis);

    const ro =
      typeof ResizeObserver !== "undefined"
        ? new ResizeObserver(() => {
            resizeRenderer();
            wake(1000);
          })
        : null;
    ro?.observe(wfCanvas);

    const mountedFullscreen = fullscreen;
    if (st0.wfOn) wake(1800);

    return () => {
      // Előzmény megőrzése, ha a komponens teljes képernyő és rendes nézet között vált
      preservedRef.current = {
        waterfallData: eng.waterfallData,
        lastRawSpec: eng.lastRawSpec,
        liveTime: eng.liveTime,
        lastSignal: eng.lastSignal,
        fsHist10s: eng.fsHist10s,
        fsRange: eng.fsRange,
      };
      stopLoop();
      unsubSpec();
      document.removeEventListener("visibilitychange", onVis);
      ro?.disconnect();
      if (eng.mesh) {
        eng.scene?.remove(eng.mesh);
        eng.mesh.material?.dispose?.();
      }
      if (eng.wireMesh) {
        eng.scene?.remove(eng.wireMesh);
        eng.wireMesh.material?.dispose?.();
      }
      if (eng.geometry) eng.geometry.dispose?.();
      if (eng.grid) {
        eng.scene?.remove(eng.grid);
        eng.grid.geometry?.dispose?.();
        eng.grid.material?.dispose?.();
      }
      if (eng.skirt) {
        eng.scene?.remove(eng.skirt);
        eng.skirt.material?.dispose?.();
      }
      if (eng.skirtGeo) eng.skirtGeo.dispose?.();
      if (eng.renderer) {
        eng.renderer.dispose?.();
        // A WebGL-kapcsolat azonnali elengedése (egyszerre egy WebGL-környezet lehet). StrictMode-ban
        // ugyanaz a vászon marad azonos nézetben, ott nem szabad eldobni; nézetváltáskor vagy unmountkor igen.
        if (!wfCanvas.isConnected || fullscreenRef.current !== mountedFullscreen) {
          eng.renderer.forceContextLoss?.();
        }
      }
      engineRef.current = null;
    };
  }, [threeLoaded, fullscreen]);

  // Beállítás-, tartomány- vagy témaváltozáskor szinkronizálás
  useEffect(() => {
    engineRef.current?.syncConfig();
  }, [wfOn, wfLevel, wfFlowUp, wfTimeSteps, wfCamera, wfKeystone, wfFade, theme, occluded, wsConnected]);

  return (
    <div
      className="flex flex-col gap-2 h-full min-h-0"
      data-testid="waterfall-stage"
      data-freq-min={makeFreqAxis(WF_FREQ_RANGE).fMin}
      data-freq-max={makeFreqAxis(WF_FREQ_RANGE).fMax}
    >
      {/* Vízesés vezérlősáv (F-023, F-024) */}
      <div className="flex items-center gap-2 flex-wrap">
        <button
          type="button"
          role="switch"
          aria-checked={wfOn}
          className="aq-led-switch"
          onClick={() => setWfOption({ wfOn: !wfOn })}
          data-testid="btn-wf-on"
        >
          <span className="aq-led-dot" aria-hidden="true" />
          <span>{wfOn ? t("wf.on") : t("wf.off")}</span>
        </button>

        {wfOn && (
          <>
            <select
              className="aq-select"
              value={effectiveLevel}
              onChange={(e) => setWfOption({ wfLevel: Number(e.target.value) as 1 | 2 | 3 | 4 })}
              aria-label={t("wf.levelTitle")}
              title={t("wf.levelTitle")}
              data-testid="select-wf-level"
            >
              <option value={1}>{t("wf.lv1")}</option>
              <option value={2} disabled={!webglAvailable}>
                {t("wf.lv2")}
              </option>
              <option value={3} disabled={!webglAvailable}>
                {t("wf.lv3")}
              </option>
              <option value={4} disabled={!webglAvailable}>
                {t("wf.lv4")}
              </option>
            </select>

            {!is2d && (
              <button
                type="button"
                className="aq-btn aq-btn-ghost"
                title={t("strip.flowTitle")}
                onClick={() => setWfOption({ wfFlowUp: !wfFlowUp })}
                data-testid="btn-wf-flow"
              >
                {wfFlowUp ? (
                  <ArrowUp size={13} aria-hidden="true" />
                ) : (
                  <ArrowDown size={13} aria-hidden="true" />
                )}
                <span>{wfFlowUp ? t("strip.flowUp") : t("strip.flowDown")}</span>
              </button>
            )}

            {/* 3D részletes beállítások Popover (F-024) */}
            {!is2d && (
              <Popover.Root>
                <Popover.Trigger className="aq-btn aq-btn-ghost" data-testid="btn-wf-settings">
                  <SlidersHorizontal size={13} aria-hidden="true" />
                  <span>{t("nav.settings")}</span>
                </Popover.Trigger>
                <Popover.Portal>
                  <Popover.Positioner className="aq-popover-positioner" sideOffset={6} align="start">
                    <Popover.Popup className="aq-popover-panel p-3 flex flex-col gap-2.5 min-w-[270px]">
                      <label className="flex items-center justify-between gap-2 text-[12px] text-ink-muted">
                        <span>{t("strip.time")}</span>
                        <select
                          className="aq-select"
                          value={wfTimeSteps}
                          onChange={(e) =>
                            setWfOption({ wfTimeSteps: Number(e.target.value) as 60 | 120 | 180 })
                          }
                          data-testid="select-wf-timesteps"
                        >
                          <option value={60}>{t("strip.t60")}</option>
                          <option value={120}>{t("strip.t120")}</option>
                          <option value={180}>{t("strip.t180")}</option>
                        </select>
                      </label>

                      <div className="flex items-center justify-between gap-2 text-[12px] text-ink-muted">
                        <span>{t("cam.initial")}</span>
                        <div className="aq-seg" role="group">
                          {(["iso", "side", "top"] as const).map((cam) => (
                            <button
                              key={cam}
                              type="button"
                              aria-pressed={wfCamera === cam}
                              onClick={() => setWfOption({ wfCamera: cam })}
                              data-testid={`btn-wf-cam-${cam}`}
                            >
                              {t(`cam.${cam}`)}
                            </button>
                          ))}
                        </div>
                      </div>

                      <div className="flex items-center justify-between gap-2 text-[12px] text-ink-muted">
                        <span>{t("strip.keystone")}</span>
                        <div className="flex items-center gap-1">
                          <button
                            type="button"
                            className="aq-btn aq-btn-ghost px-2"
                            disabled={wfKeystone <= WF_KEYSTONE_MIN}
                            title={t("strip.keystoneLess")}
                            onClick={() => setWfOption({ wfKeystone: Math.max(WF_KEYSTONE_MIN, wfKeystone - 1) })}
                            data-testid="btn-wf-keystone-less"
                          >
                            −
                          </button>
                          <span className="font-mono text-[11px] tabular-nums min-w-[30px] text-center text-ink">
                            {wfKeystone > 0 ? `+${wfKeystone}` : String(wfKeystone)}
                          </span>
                          <button
                            type="button"
                            className="aq-btn aq-btn-ghost px-2"
                            disabled={wfKeystone >= WF_KEYSTONE_MAX}
                            title={t("strip.keystoneMore")}
                            onClick={() => setWfOption({ wfKeystone: Math.min(WF_KEYSTONE_MAX, wfKeystone + 1) })}
                            data-testid="btn-wf-keystone-more"
                          >
                            +
                          </button>
                          {wfKeystone !== 0 && (
                            <button
                              type="button"
                              className="aq-btn aq-btn-ghost px-1.5"
                              title={t("strip.keystoneReset")}
                              aria-label={t("strip.keystoneReset")}
                              onClick={() => setWfOption({ wfKeystone: 0 })}
                            >
                              <RotateCcw size={12} aria-hidden="true" />
                              <span>{t("zoom.reset")}</span>
                            </button>
                          )}
                        </div>
                      </div>

                      <label className="flex items-center justify-between gap-2 text-[12px] text-ink-muted">
                        <span>{t("strip.fade")}</span>
                        <div className="flex items-center gap-1.5">
                          <input
                            type="range"
                            min={0}
                            max={100}
                            value={wfFade}
                            onChange={(e) => setWfOption({ wfFade: Number(e.target.value) })}
                            className="aq-range w-[100px]"
                            {...sliderReset(t, `${DEFAULT_WF_FADE}%`, () => setWfOption({ wfFade: DEFAULT_WF_FADE }))}
                            data-testid="slider-wf-fade"
                          />
                          <span className="font-mono text-[11px] tabular-nums min-w-[34px] text-end text-ink">
                            {wfFade}%
                          </span>
                        </div>
                      </label>

                      <div className="text-[11px] font-mono text-ink-subtle text-end border-t border-border pt-1.5">
                        {t("strip.resolution", { bins: FREQ_BINS, steps: wfTimeSteps })}
                      </div>
                    </Popover.Popup>
                  </Popover.Positioner>
                </Popover.Portal>
              </Popover.Root>
            )}
          </>
        )}

        {/* Jobb oldal: lineáris fázis jelvény + teljes képernyő gomb */}
        <div className="ms-auto flex items-center gap-2">
          {eqOn && eqMode !== 0 && (
            <span
              className="text-[11px] text-warn-text border border-border rounded-sm bg-surface-2 px-2 py-0.5"
              title={bassMinPhase ? `${t("prering.title")} ${t("eq.linNarrowBass")}` : t("prering.title")}
            >
              {t("prering.text")}
            </span>
          )}
          {wfOn && (
            <button
              ref={fsBtnRef}
              type="button"
              className="aq-analog-fs-btn"
              title={t("analog.fullscreen.enterTitle")}
              onClick={openFullscreen}
              data-testid="btn-wf-fullscreen"
            >
              <Maximize2 size={13} aria-hidden="true" />
              <span>{t("analog.fullscreen.enter")}</span>
            </button>
          )}
        </div>
      </div>

      {/* Vászonkonténer (RTL-ben is balról jobbra frekvenciatengely). Teljes képernyő alatt üres helyőrző marad. */}
      {fullscreen ? (
        <div
          dir="ltr"
          className="relative flex-1 min-h-[160px] w-full rounded-md border border-border bg-surface-0 overflow-hidden"
          data-testid="waterfall-inline-placeholder"
        />
      ) : (
        <div
          dir="ltr"
          className="relative flex-1 min-h-[160px] w-full rounded-md border border-border bg-surface-0 overflow-hidden"
          onDoubleClick={wfOn ? openFullscreen : undefined}
          data-testid="waterfall-canvas-host"
        >
          {!wfOn && (
            <div className="absolute inset-0 flex items-center justify-center text-[13px] text-ink-muted">
              {t("wf.offNote")}
            </div>
          )}

          <canvas
            key="wf-3d-inline"
            ref={wfCanvasRef}
            className={`block w-full h-full ${wfOn && !is2d ? "" : "hidden"}`}
            data-testid="waterfall-3d-canvas"
          />

          <canvas
            key="wf-2d-inline"
            ref={spec2dRef}
            className={`block w-full h-full ${wfOn && is2d ? "" : "hidden"}`}
            data-testid="waterfall-2d-canvas"
          />

          {/* 3D frekvenciaskála overlay (F-025) */}
          <canvas
            key="wf-scale-inline"
            ref={scaleCanvasRef}
            className={`pointer-events-none absolute inset-x-0 bottom-0 h-[30px] w-full ${
              wfOn && !is2d ? "" : "hidden"
            }`}
          />

          {/* Élő tartomány markerek (R2 transform alapú, képkockánkénti canvas-rajzolás nélkül) */}
          {wfOn && (
            <div className="pointer-events-none absolute inset-x-0 bottom-0 h-[30px]">
              <div
                ref={rangeBarRef}
                className="hidden absolute top-[8px] left-0 h-[3px] w-full origin-left bg-accent/80"
              />
              <div
                ref={markLoRef}
                className="hidden absolute top-[4px] left-0 h-[11px] w-[1.5px] bg-accent-text"
              />
              <div
                ref={markHiRef}
                className="hidden absolute top-[4px] left-0 h-[11px] w-[1.5px] bg-warn-text"
              />
              <span
                ref={statMinRef}
                className="absolute bottom-[2px] left-1.5 font-mono text-[10px] text-ink-muted tabular-nums"
              />
              <span
                ref={statMaxRef}
                className="absolute bottom-[2px] right-1.5 font-mono text-[10px] text-ink-muted tabular-nums"
              />
            </div>
          )}
        </div>
      )}

      {fullscreen && wfOn && (
        <StageFullscreen
          dialogLabel={t("wf.fullscreen.dialogLabel")}
          dialogTestId="waterfall-fullscreen"
          dialogClassName="aq-wf-fs"
          barTestIdPrefix="wf-fs"
          exitBtnTestId="btn-wf-fs-exit"
          t={t}
          onClose={closeFullscreen}
        >
          {({ exit }) => (
            <div
              dir="ltr"
              className="aq-wf-fs-stage"
              onDoubleClick={exit}
              data-testid="waterfall-fs-stage"
              data-freq-min={makeFreqAxis(WF_FREQ_RANGE).fMin}
              data-freq-max={makeFreqAxis(WF_FREQ_RANGE).fMax}
            >
              <canvas
                key="wf-3d-fs"
                ref={wfCanvasRef}
                className={`block w-full h-full ${!is2d ? "" : "hidden"}`}
                data-testid="waterfall-3d-canvas"
              />

              <canvas
                key="wf-2d-fs"
                ref={spec2dRef}
                className={`block w-full h-full ${is2d ? "" : "hidden"}`}
                data-testid="waterfall-2d-canvas"
              />

              <canvas
                key="wf-scale-fs"
                ref={scaleCanvasRef}
                className={`pointer-events-none absolute inset-x-0 bottom-0 h-[30px] w-full ${
                  !is2d ? "" : "hidden"
                }`}
              />

              <div className="pointer-events-none absolute inset-x-0 bottom-0 h-[30px]">
                <div
                  ref={rangeBarRef}
                  className="hidden absolute top-[8px] left-0 h-[3px] w-full origin-left bg-accent/80"
                />
                <div
                  ref={markLoRef}
                  className="hidden absolute top-[4px] left-0 h-[11px] w-[1.5px] bg-accent-text"
                />
                <div
                  ref={markHiRef}
                  className="hidden absolute top-[4px] left-0 h-[11px] w-[1.5px] bg-warn-text"
                />
                <span
                  ref={statMinRef}
                  className="absolute bottom-[2px] left-1.5 font-mono text-[10px] text-ink-muted tabular-nums"
                />
                <span
                  ref={statMaxRef}
                  className="absolute bottom-[2px] right-1.5 font-mono text-[10px] text-ink-muted tabular-nums"
                />
              </div>
            </div>
          )}
        </StageFullscreen>
      )}
    </div>
  );
}
