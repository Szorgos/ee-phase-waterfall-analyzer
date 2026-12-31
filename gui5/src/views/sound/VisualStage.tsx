import { useCallback, useEffect, useRef, useState } from "react";
import { Popover } from "@base-ui/react/popover";
import { ChevronDown, Maximize2, RotateCcw, SlidersHorizontal } from "lucide-react";
import { SegmentedControl } from "@/components/ui/SegmentedControl";
import { loadLocalThree, type ThreeRuntime } from "@/dsp/threeLoader";
import { BeatEstimator, turnSecForBpm } from "@/dsp/visual/beat";
import { FunnelRenderer } from "@/dsp/visual/funnelRenderer";
import { VisualGlow } from "@/dsp/visual/glow";
import { GpuTimer, QualityGovernor } from "@/dsp/visual/governor";
import { LabelLayer, scaleLabels } from "@/dsp/visual/labels";
import { NoteDetector } from "@/dsp/visual/noteDetector";
import { getPaletteDef, paletteGradientCss, VISUAL_PALETTES } from "@/dsp/visual/palettes";
import { pearlLabelPoint, PearlsRenderer } from "@/dsp/visual/pearlsRenderer";
import { PearlTubeRenderer } from "@/dsp/visual/pearltubeRenderer";
import {
  buildVisualRemapTable,
  CalmBrightnessLimiter,
  LevelReference,
  peakTiltedLevel,
  processSpectrumBand,
  VIS_BINS,
  VisualHistoryRing,
  type VisualRemapTable,
} from "@/dsp/visual/spectrumAdapter";
import { tubeLabelPoint, TubeRenderer } from "@/dsp/visual/tubeRenderer";
import { TunnelRenderer } from "@/dsp/visual/tunnelRenderer";
import {
  clampView,
  DEFAULT_VISUAL_SETTINGS,
  DEFAULT_VISUAL_VIEWS,
  VISUAL_KINDS,
  visualNeedsStereo,
  type TunnelDirection,
  type TunnelMotion,
  type VisualKind,
  type VisualView,
} from "@/dsp/visual/types";
import { translate } from "@/i18n";
import { sliderReset } from "@/components/sliderReset";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import type { SpectrumMessage } from "@/ws/protocol";
import { getLastSpectrum, setSpectrumDetail, subscribeSpectrum } from "@/ws/session";
import { StageFullscreen } from "./StageFullscreen";
import { wfRenderPixelRatio } from "./WaterfallCanvas";

const STEP_FPS = 30;
const STEP_MS = 1000 / STEP_FPS;
const FRAME_FULL_MS = 1000 / 60;
const FRAME_ECO_MS = 1000 / 30;
const HISTORY_CAPACITY = 640; // 21 másodperc 30 Hz-en (a 20 mp-es fordulathoz is elég)
const PEARL_MAX_AGE_SEC = 18;
const IDLE_AFTER_MS = 12000;
/** A látvány minden témában sötét alapon van, mint egy vetítővászon: a fény csak így látszik. */
const DARK_STAGE_BG = "#0e0d0b";
const DARK_STAGE_RGB = [14 / 255, 13 / 255, 11 / 255] as const;

function speedTextKey(speed: number): string {
  if (speed <= 0.75) return "vis.speed.slow";
  if (speed >= 1.35) return "vis.speed.fast";
  return "vis.speed.medium";
}

function readReducedMotion(): boolean {
  if (typeof window === "undefined" || typeof window.matchMedia !== "function") return false;
  try {
    return window.matchMedia("(prefers-reduced-motion: reduce)").matches;
  } catch {
    return false;
  }
}

/**
 * „Látvány” nézet a Hangzás lapon: öt zenére mozgó 3D-s látvány (Időcső, Alagút, Tölcsér, Gyöngyök, Gyöngycső).
 * - Kizárólag a helyi three.min.js-t használja (`loadLocalThree`).
 * - A `subscribe stereo: 1` kérést kizárólag az Alagút és a Tölcsér látványnál tartja aktívan.
 * - Üresjáratban, elrejtve vagy takart ablaknál megállítja a rajzolást; elhagyáskor elengedi a WebGL-környezetet.
 */
export function VisualStage() {
  const canvasRef = useRef<HTMLCanvasElement | null>(null);
  const fsBtnRef = useRef<HTMLButtonElement | null>(null);
  // A nézet húzás közben csak itt él; elengedéskor kerül a mentett beállítások közé
  const viewRef = useRef<VisualView | null>(null);
  const [bpm, setBpm] = useState(0);

  const [webglAvailable, setWebglAvailable] = useState(true);
  const [threeLoaded, setThreeLoaded] = useState(Boolean(typeof window !== "undefined" && window.THREE));
  const [fullscreen, setFullscreen] = useState(false);
  const [paletteOpen, setPaletteOpen] = useState(false);
  const [reducedMotion, setReducedMotion] = useState(readReducedMotion);

  const fullscreenRef = useRef(false);
  fullscreenRef.current = fullscreen;
  const reducedMotionRef = useRef(reducedMotion);
  reducedMotionRef.current = reducedMotion;

  const lang = useAppStore((s) => s.lang);
  const occluded = useAppStore((s) => s.occluded);
  const wsConnected = useAppStore((s) => s.connectionPhase === "connected");

  const hasEngineState = useDspStore((s) => s.hasEngineState);
  const caps = useDspStore((s) => s.caps);
  const wfLevel = useDspStore((s) => s.wfLevel);
  const visual = useDspStore((s) => s.visual);
  const setVisualActive = useDspStore((s) => s.setVisualActive);
  const setVisualPalette = useDspStore((s) => s.setVisualPalette);
  const setVisualOption = useDspStore((s) => s.setVisualOption);
  const setWfOption = useDspStore((s) => s.setWfOption);
  /** Dupla kattintás egy látványbeállítás csúszkáján: vissza az alapértékre. */
  const resetVisual = (
    key: "tunnelSpeed" | "tubeDiameter" | "pearltubeDiameter" | "tubeTurnSec" | "pearltubeTurnSec" | "funnelSpeed" | "pearlsSpeed",
    shown: (v: number) => string
  ) => sliderReset(t, shown(DEFAULT_VISUAL_SETTINGS[key]), () => setVisualOption({ [key]: DEFAULT_VISUAL_SETTINGS[key] }));

  const t = useCallback((key: string, vars?: Record<string, string | number>) => translate(lang, key, vars), [lang]);

  const active = visual.active;
  const activePalette = visual.palettes[active];
  const needsStereo = visualNeedsStereo(active);
  const engineHasStereo = caps.includes("spectrum_stereo");
  const showMonoFallback = needsStereo && wsConnected && hasEngineState && !engineHasStereo;

  // Finomabb (320 sávos) spektrum, amíg a Fényjáték látszik; külön bal/jobb csak az Alagútnál és a Tölcsérnél
  useEffect(() => {
    setSpectrumDetail({ stereo: needsStereo, bands: 320 });
  }, [needsStereo]);
  useEffect(() => () => setSpectrumDetail(null), []);

  // Másik látványnál annak a mentett nézete érvényes
  useEffect(() => {
    viewRef.current = null;
  }, [active]);

  const saveView = useCallback(
    (kind: VisualKind, view: VisualView) => {
      const cur = useDspStore.getState().visual;
      setVisualOption({ views: { ...cur.views, [kind]: clampView(kind, view) } });
    },
    [setVisualOption]
  );

  // Forgatás húzással, nagyítás görgővel, billentyűzettel a nyilak, + és −, alaphelyzet: Home. Magától nem mozog.
  useEffect(() => {
    const canvas = canvasRef.current;
    if (!canvas) return;
    let from: { x: number; y: number; view: VisualView; kind: VisualKind } | null = null;
    let wheelTimer: ReturnType<typeof setTimeout> | null = null;
    const current = (): { kind: VisualKind; view: VisualView } => {
      const vis = useDspStore.getState().visual;
      return { kind: vis.active, view: viewRef.current ?? vis.views[vis.active] };
    };
    const show = (kind: VisualKind, view: VisualView) => {
      viewRef.current = clampView(kind, view);
      engineRef.current?.wake(800);
    };
    const commit = () => {
      if (!viewRef.current) return;
      saveView(useDspStore.getState().visual.active, viewRef.current);
      viewRef.current = null;
    };
    const onDown = (e: PointerEvent) => {
      if (e.button !== 0) return;
      const { kind, view } = current();
      from = { x: e.clientX, y: e.clientY, view, kind };
      canvas.setPointerCapture?.(e.pointerId);
    };
    const onMove = (e: PointerEvent) => {
      if (!from) return;
      const k = 3.2 / Math.max(200, canvas.clientWidth);
      show(from.kind, { ...from.view, yaw: from.view.yaw + (e.clientX - from.x) * k, pitch: from.view.pitch - (e.clientY - from.y) * k });
    };
    const onUp = () => {
      if (from) commit();
      from = null;
    };
    const onWheel = (e: WheelEvent) => {
      e.preventDefault();
      const { kind, view } = current();
      show(kind, { ...view, zoom: view.zoom * Math.exp(-e.deltaY * 0.0012) });
      if (wheelTimer) clearTimeout(wheelTimer);
      wheelTimer = setTimeout(commit, 400);
    };
    const onKey = (e: KeyboardEvent) => {
      const { kind, view } = current();
      const step = 0.08;
      const next: Record<string, VisualView | undefined> = {
        ArrowLeft: { ...view, yaw: view.yaw - step },
        ArrowRight: { ...view, yaw: view.yaw + step },
        ArrowUp: { ...view, pitch: view.pitch + step },
        ArrowDown: { ...view, pitch: view.pitch - step },
        "+": { ...view, zoom: view.zoom * 1.08 },
        "-": { ...view, zoom: view.zoom / 1.08 },
        Home: DEFAULT_VISUAL_VIEWS[kind],
      };
      const to = next[e.key];
      if (!to) return;
      e.preventDefault();
      e.stopPropagation();
      show(kind, to);
      commit();
    };
    canvas.addEventListener("pointerdown", onDown);
    canvas.addEventListener("pointermove", onMove);
    canvas.addEventListener("pointerup", onUp);
    canvas.addEventListener("pointercancel", onUp);
    canvas.addEventListener("wheel", onWheel, { passive: false });
    canvas.addEventListener("keydown", onKey);
    return () => {
      if (wheelTimer) clearTimeout(wheelTimer);
      canvas.removeEventListener("pointerdown", onDown);
      canvas.removeEventListener("pointermove", onMove);
      canvas.removeEventListener("pointerup", onUp);
      canvas.removeEventListener("pointercancel", onUp);
      canvas.removeEventListener("wheel", onWheel);
      canvas.removeEventListener("keydown", onKey);
    };
  }, [fullscreen, threeLoaded, saveView]);

  // Rendszer „csökkentett mozgás” figyelése
  useEffect(() => {
    if (typeof window === "undefined" || typeof window.matchMedia !== "function") return;
    const mq = window.matchMedia("(prefers-reduced-motion: reduce)");
    const onChange = () => setReducedMotion(mq.matches);
    onChange();
    mq.addEventListener?.("change", onChange);
    return () => mq.removeEventListener?.("change", onChange);
  }, []);

  // Teljes képernyőre váltáskor az előzmény és a gyöngyök megmaradnak
  const preservedRef = useRef<{
    history: VisualHistoryRing;
    notes: NoteDetector;
    lastRawSpec: SpectrumMessage | null;
    liveTime: number;
    lastSignal: number;
    simTimeSec: number;
  } | null>(null);

  useEffect(
    () => () => {
      preservedRef.current = null;
    },
    []
  );

  const openFullscreen = useCallback(() => {
    setFullscreen(true);
  }, []);

  const closeFullscreen = useCallback(() => {
    setFullscreen(false);
    fsBtnRef.current?.focus();
  }, []);

  // F11 és natív teljes képernyő belépés
  useEffect(() => {
    if (fullscreen) return;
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
  }, [fullscreen, openFullscreen]);

  // Helyi Three.js betöltése
  useEffect(() => {
    let alive = true;
    if (window.THREE) {
      setThreeLoaded(true);
      return;
    }
    loadLocalThree().then((T) => {
      if (!alive) return;
      if (T) setThreeLoaded(true);
      else setWebglAvailable(false);
    });
    return () => {
      alive = false;
    };
  }, []);

  const engineRef = useRef<{
    syncConfig: () => void;
    wake: (ms?: number) => void;
  } | null>(null);

  // Fő Three.js életciklus
  useEffect(() => {
    const canvas = canvasRef.current;
    if (!canvas) return;

    const THREE: ThreeRuntime | null = window.THREE ?? null;
    let renderer: any = null;
    let scene: any = null;
    let camera: any = null;

    let glow: VisualGlow | null = null;

    if (THREE) {
      try {
        // Az élsimítást a nagyobb felbontású rajz adja. A kész kép megmarad a vásznon: 30 képnél a kijelző minden
        // második frissítésekor nincs új rajz, és ilyenkor sem hiányozhat belőle semmi. Elhagyva a Windows-féle
        // videokártya-kihasználtság nem csökkent (mérve: Iris Xe, Chrome, 2026-12-31), ezért marad
        renderer = new THREE.WebGLRenderer({ canvas, antialias: false, preserveDrawingBuffer: true });
        scene = new THREE.Scene();
        glow = VisualGlow.create(THREE, renderer, DARK_STAGE_RGB);
        // Összeadódó fénynél a háttér fekete, az alapszínt a végső árnyaló adja hozzá
        scene.background = new THREE.Color(glow ? "#000000" : DARK_STAGE_BG);
        const w0 = Math.max(1, canvas.clientWidth || 640);
        const h0 = Math.max(1, canvas.clientHeight || 360);
        camera = new THREE.PerspectiveCamera(42, w0 / h0, 0.1, 200);
        renderer.setSize(w0, h0, false);

        // Fények a 3D gyöngyök árnyalásához (látványterv golyo() irányvektora)
        const T = THREE as any;
        if (T.AmbientLight) scene.add(new T.AmbientLight(0xffffff, glow ? 0.16 : 0.78));
        if (T.DirectionalLight) {
          const dir = new T.DirectionalLight(0xffffff, glow ? 1.0 : 1.15);
          dir.position.set(-0.45, 0.62, 0.64);
          scene.add(dir);
        }
        setWebglAvailable(true);
      } catch {
        renderer = null;
        setWebglAvailable(false);
      }
    } else if (threeLoaded) {
      setWebglAvailable(false);
    }

    if (!THREE || !renderer || !scene || !camera) {
      return;
    }

    // Látványonként egy rajzoló (egyszerre csak az aktív látható)
    const tube = new TubeRenderer(THREE, true);
    const tunnel = new TunnelRenderer(THREE);
    const funnel = new FunnelRenderer(THREE);
    const pearls = new PearlsRenderer(THREE);
    const pearltube = new PearlTubeRenderer(THREE);

    const groups: Record<VisualKind, any> = {
      tube: tube.group,
      tunnel: tunnel.group,
      funnel: funnel.group,
      pearls: pearls.group,
      pearltube: pearltube.group,
    };
    for (const k of VISUAL_KINDS) {
      groups[k].visible = false;
      scene.add(groups[k]);
    }

    const saved = preservedRef.current;
    const history = saved?.history ?? new VisualHistoryRing(HISTORY_CAPACITY, VIS_BINS);
    const notes = saved?.notes ?? new NoteDetector();
    const calm = new CalmBrightnessLimiter();
    const levelRef = new LevelReference();
    const labelPos = new Float32Array(3);
    const labelLayer = LabelLayer.create(THREE);
    const beat = new BeatEstimator();
    const prevBass = new Float32Array(VIS_BINS);
    const bassNow = new Float32Array(VIS_BINS);
    let shownBpm = 0;
    let heldBpm = 0;
    // A fordulat ideje lágyan követi az ütemet; látványonként külön indul a beállított időről
    const turnNow: Partial<Record<VisualKind, number>> = {};
    let tubeLen = 6.6;
    let pearlWidth = 7;
    // Automatikus visszavétel: a választott fokozathoz tartozik, fokozatváltáskor elölről indul
    let governor: QualityGovernor | null = null;
    const quality = () => {
      const lvl = useDspStore.getState().wfLevel;
      if (!governor || governor.level !== lvl) governor = new QualityGovernor(lvl, Boolean(glow));
      return governor;
    };
    const gpuTimer = GpuTimer.create(renderer.getContext?.());
    // A kijelző frissítési ideje: a legrövidebb eddig látott képkockaköz (60 Hz alatti kijelzőt nem feltételez)
    let vsyncMs = 1000 / 60;
    let lastRaf = 0;

    // Előre foglalt munkapufferek (zéró képkockánkénti allokáció)
    let remap: VisualRemapTable | null = null;
    const scratch = new Float32Array(VIS_BINS);
    const smMono = new Float32Array(VIS_BINS);
    const smLeft = new Float32Array(VIS_BINS);
    const smRight = new Float32Array(VIS_BINS);
    const outMono = new Float32Array(VIS_BINS);
    const outLeft = new Float32Array(VIS_BINS);
    const outRight = new Float32Array(VIS_BINS);
    const rawForNotes = new Float32Array(VIS_BINS);
    const zeroSlice = new Float32Array(VIS_BINS);

    let lastRawSpec: SpectrumMessage | null = saved?.lastRawSpec ?? null;
    let liveTime = saved?.liveTime ?? 0;
    let lastSignal = saved?.lastSignal ?? 0;
    let simTimeSec = saved?.simTimeSec ?? 0;
    let lastDraw = 0;
    let lastStep = 0;
    let wakeUntil = performance.now() + 1400;
    let rafId: number | null = null;
    const perf = { kind: "tube" as VisualKind, frames: 0, sumMs: 0, avgMs: 0, lastMs: 0, hdr: Boolean(glow), glow: false, step: 0, compact: Boolean(glow?.compact) };
    (window as any).__aqVisualPerf = perf;

    const viewOf = (kind: VisualKind): VisualView => viewRef.current ?? useDspStore.getState().visual.views[kind];

    // Látószög (fok) és távolság látványonként; a nagyítás a távolságot, az Alagútban a látószöget változtatja
    const CAMERA: Record<VisualKind, readonly [number, number]> = {
      tube: [38, 7.2],
      pearltube: [44, 7.2],
      tunnel: [60, 0],
      funnel: [48, 7.4],
      pearls: [46, 7.0],
    };

    const applyCamera = (kind: VisualKind) => {
      const aspect = Math.max(0.2, (canvas.clientWidth || 640) / Math.max(1, canvas.clientHeight || 360));
      const view = viewOf(kind);
      const [baseFov, dist] = CAMERA[kind];
      let tan = Math.tan((baseFov * Math.PI) / 360);
      if (kind === "tunnel") {
        camera.fov = (Math.atan(tan / view.zoom) * 360) / Math.PI;
        camera.position.set(0, 0, 0);
        camera.rotation?.set?.(view.pitch, view.yaw, 0);
      } else {
        // Magas, keskeny ablakban a látószög nő, hogy a látvány széle ne lógjon ki
        if (aspect < 1.45) tan *= 1.45 / aspect;
        camera.fov = (Math.atan(tan) * 360) / Math.PI;
        camera.position.set(0, 0, dist / view.zoom);
        camera.rotation?.set?.(0, 0, 0);
        // A cső és a skála a kép teljes szélességét kitölti
        const visible = 2 * tan * dist * aspect;
        tubeLen = Math.max(5, Math.min(16, visible * 0.86));
        pearlWidth = Math.max(4.5, Math.min(13, visible * 0.7));
      }
      // A közeli vágósík távolabb: így pontosabb, mi van elöl és mi hátul
      camera.near = kind === "tunnel" ? 0.1 : 0.4;
      camera.far = kind === "tunnel" ? 200 : 80;
      camera.aspect = aspect;
      camera.updateProjectionMatrix();
    };

    const turnFor = (kind: "tube" | "pearltube", dtSec: number): number => {
      const vis = useDspStore.getState().visual;
      const set = kind === "tube" ? vis.tubeTurnSec : vis.pearltubeTurnSec;
      const rawBpm = vis.turnByBeat ? beat.bpm() : 0;
      // Az ütem apró ingadozását nem követi, mert az az egész csövet nyújtaná
      if (rawBpm <= 0 || heldBpm <= 0 || Math.abs(rawBpm / heldBpm - 1) > 0.05) heldBpm = rawBpm;
      const beatBpm = heldBpm;
      const target = beatBpm > 0 ? turnSecForBpm(beatBpm) : set;
      const cur = turnNow[kind] ?? target;
      const maxStep = 0.35 * dtSec;
      const next = cur + Math.max(-maxStep, Math.min(maxStep, target - cur));
      turnNow[kind] = Math.abs(target - next) < 0.01 ? target : next;
      return turnNow[kind]!;
    };

    const resizeRenderer = () => {
      const w = canvas.clientWidth;
      const h = canvas.clientHeight;
      if (w > 0 && h > 0) {
        const dpr = wfRenderPixelRatio(w, h, window.devicePixelRatio || 1, quality().quality.canvasLevel);
        renderer.setPixelRatio(dpr);
        renderer.setSize(w, h, false);
        applyCamera(useDspStore.getState().visual.active);
      }
    };

    const canAnimate = () => {
      if (document.hidden || useAppStore.getState().occluded) return false;
      return true;
    };

    const isAsleep = (now: number) => {
      const fresh = Boolean(lastRawSpec?.levels?.length && now - liveTime < 500);
      if (fresh) {
        lastSignal = now;
        return false;
      }
      if (now < wakeUntil) return false;
      return !history.hasEnergy() && notes.aliveCount() === 0 && now - lastSignal > IDLE_AFTER_MS;
    };

    const stepSimulation = (now: number, fresh: boolean) => {
      if (!lastStep) lastStep = now - STEP_MS;
      let steps = Math.floor((now - lastStep) / STEP_MS);
      if (steps <= 0) return;
      if (steps > 4) {
        // Lassú gépen kimaradt lépések: az ütemmérő órája ettől még pontosan jár
        beat.skip(steps - 4);
        steps = 4;
        lastStep = now;
      } else {
        lastStep += steps * STEP_MS;
      }

      const raw = fresh ? lastRawSpec : null;
      const srcM = raw?.levels && raw.levels.length > 0 ? raw.levels : null;
      const hasStereoArrays = Boolean(
        srcM &&
          Array.isArray(raw?.levels_l) &&
          raw!.levels_l!.length === srcM.length &&
          Array.isArray(raw?.levels_r) &&
          raw!.levels_r!.length === srcM.length
      );

      for (let st = 0; st < steps; st++) {
        simTimeSec += 1 / STEP_FPS;
        if (srcM) {
          remap = buildVisualRemapTable(srcM.length, raw?.f0, remap);
          let peak = peakTiltedLevel(srcM, remap);
          if (hasStereoArrays) {
            peak = Math.max(peak, peakTiltedLevel(raw!.levels_l!, remap), peakTiltedLevel(raw!.levels_r!, remap));
          }
          const ref = levelRef.step(peak, 1 / STEP_FPS);
          processSpectrumBand(srcM, remap, scratch, smMono, outMono, 0.84, ref);
          bassNow.set(scratch);
          if (hasStereoArrays) {
            processSpectrumBand(raw!.levels_l!, remap, scratch, smLeft, outLeft, 0.84, ref);
            processSpectrumBand(raw!.levels_r!, remap, scratch, smRight, outRight, 0.84, ref);
          } else {
            outLeft.set(outMono);
            outRight.set(outMono);
          }
          // Nyers 0..1 sávok a hangfelismeréshez (7 dB növekedéshez)
          const { i0, i1, w1 } = remap;
          for (let b = 0; b < VIS_BINS; b++) {
            const a = srcM[i0[b]!] ?? 0;
            const c = srcM[i1[b]!] ?? 0;
            rawForNotes[b] = a + (c - a) * w1[b]!;
          }
          // Az ütemhez: mennyivel erősödtek a mélyek és az alsó közép az előző lépés óta
          let onset = 0;
          for (let b = 0; b < VIS_BINS * 0.5; b++) {
            const d = bassNow[b]! - prevBass[b]!;
            if (d > 0) onset += b < VIS_BINS * 0.27 ? d * 2 : d;
          }
          prevBass.set(bassNow);
          beat.push(onset, STEP_FPS);
          history.push(outMono, outLeft, outRight);
          notes.update(rawForNotes, outMono, simTimeSec, PEARL_MAX_AGE_SEC);
        } else {
          // Csend / kapcsolat nélkül: lágy lecsengés az üres alapra (soha nem rajzol kitalált zenét)
          for (let b = 0; b < VIS_BINS; b++) {
            smMono[b] = smMono[b]! * 0.82;
            smLeft[b] = smLeft[b]! * 0.82;
            smRight[b] = smRight[b]! * 0.82;
            outMono[b] = smMono[b]! < 0.001 ? 0 : smMono[b]!;
            outLeft[b] = smLeft[b]! < 0.001 ? 0 : smLeft[b]!;
            outRight[b] = smRight[b]! < 0.001 ? 0 : smRight[b]!;
          }
          history.push(outMono, outLeft, outRight);
          beat.push(0, STEP_FPS);
          notes.update(zeroSlice, outMono, simTimeSec, PEARL_MAX_AGE_SEC);
        }
      }
    };

    const drawFrame = (now: number) => {
      const t0 = performance.now();
      const dsp = useDspStore.getState();
      const vis = dsp.visual;
      const kind = vis.active;
      const pal = vis.palettes[kind];
      const hdr = Boolean(glow);
      const rm = reducedMotionRef.current;

      const fresh = Boolean(lastRawSpec?.levels?.length && now - liveTime < 500);
      stepSimulation(now, fresh);

      for (const k of VISUAL_KINDS) groups[k].visible = k === kind;
      applyCamera(kind);
      const view = viewOf(kind);
      const q = quality();
      glow?.resize(dsp.wfLevel > 2, q.quality.ssMax);
      const lineGain = glow?.lineGain ?? 1;

      // Nyugalom (villogásgátlás): a globális fényerő-szorzó lassan, simítottan követi az átlagos szintet
      const dtSec = lastDraw > 0 ? Math.min(0.1, (now - lastDraw) / 1000) : 1 / 60;
      const calmLevel = calm.step(0.92 + 0.16 * history.bassPulse(), dtSec);
      // A csöveknél és a gyöngyöknél a kész rajz fénye nem változhat a zenével
      const calmGain = kind === "tunnel" || kind === "funnel" ? calmLevel : 1;
      // A mozgás két szelet között is egyenletes
      const phase = Math.max(0, Math.min(1, (now - lastStep) / STEP_MS));
      const timeSec = simTimeSec + phase / STEP_FPS;

      const common = { palette: pal, calmGain, hdr, lineGain, view, phase };
      if (kind === "tube") {
        tube.update({
          ...common,
          history,
          turnSec: turnFor("tube", dtSec),
          diameter: vis.tubeDiameter,
          length: tubeLen,
          dimFactor: 1.0,
          stepsPerSec: STEP_FPS,
        });
      } else if (kind === "tunnel") {
        tunnel.update({
          ...common,
          history,
          timeSec,
          direction: vis.tunnelDirection,
          motion: vis.tunnelMotion,
          speed: vis.tunnelSpeed,
          reducedMotion: rm,
        });
      } else if (kind === "funnel") {
        funnel.update({ ...common, history, speed: vis.funnelSpeed, reducedMotion: rm });
      } else if (kind === "pearls") {
        pearls.update({ ...common, pearls: notes.pearls, timeSec, speed: vis.pearlsSpeed, width: pearlWidth });
      } else {
        pearltube.update({
          ...common,
          history,
          pearls: notes.pearls,
          timeSec,
          turnSec: turnFor("pearltube", dtSec),
          diameter: vis.pearltubeDiameter,
          length: tubeLen,
          reducedMotion: rm,
          stepsPerSec: STEP_FPS,
        });
      }

      perf.glow = hdr && q.quality.glow;
      perf.step = q.step;
      if (glow) glow.render(scene, camera, perf.glow);
      else renderer.render(scene, camera);
      drawLabels(kind, view);
      const nowBpm = Math.round(beat.bpm());
      if (nowBpm !== shownBpm) {
        shownBpm = nowBpm;
        setBpm(nowBpm);
      }
      perf.kind = kind;
      perf.lastMs = performance.now() - t0;
      perf.sumMs += perf.lastMs;
      perf.frames++;
      perf.avgMs = perf.sumMs / perf.frames;
    };

    // Skálafeliratok a 3D-képben
    const drawLabels = (kind: VisualKind, view: VisualView) => {
      const list = scaleLabels(kind);
      if (!labelLayer || list.length === 0) return;
      const w = canvas.clientWidth;
      const h = canvas.clientHeight;
      if (w < 1 || h < 1) return;
      const vis = useDspStore.getState().visual;
      labelLayer.setLabels(list, fullscreenRef.current ? 14 : 11, canvas.width / w);
      const tan = Math.tan((camera.fov * Math.PI) / 360);
      const diameter = kind === "tube" ? vis.tubeDiameter : vis.pearltubeDiameter;
      for (let i = 0; i < list.length; i++) {
        const l = list[i]!;
        if (kind === "pearls") pearlLabelPoint(l, view, pearlWidth, vis.pearlsSpeed, labelPos);
        else tubeLabelPoint(l.value, view, diameter, tubeLen, labelPos);
        const d = camera.position.z - labelPos[2]!;
        const x = (0.5 + labelPos[0]! / (2 * d * tan * camera.aspect)) * w;
        const y = (0.5 - labelPos[1]! / (2 * d * tan)) * h;
        labelLayer.place(i, l.anchor, x, y, d > 0.5 && x > 4 && x < w - 4 && y > 4 && y < h - 8);
      }
      labelLayer.render(renderer, w, h);
    };

    const stopLoop = () => {
      if (rafId !== null) {
        window.cancelAnimationFrame(rafId);
        rafId = null;
      }
    };

    const tick = (now: number) => {
      rafId = null;
      if (!canAnimate()) return;
      if (isAsleep(now)) return;

      if (lastRaf && now - lastRaf >= 4) vsyncMs = Math.min(vsyncMs, now - lastRaf);
      lastRaf = now;
      const gov = quality();
      const baseInterval = reducedMotionRef.current || gov.quality.fps === 30 ? FRAME_ECO_MS : FRAME_FULL_MS;
      const focused = document.hasFocus();
      const interval = focused ? baseInterval : Math.max(baseInterval, FRAME_ECO_MS);

      if (!lastDraw || now - lastDraw >= interval - 2) {
        // Csak előtérben futó, folyamatos rajzolásnál mérünk; a kimaradás utáni első kép nem számít
        const gpuMs = gpuTimer?.poll() ?? null;
        if (focused && lastDraw && now - lastDraw < 250) {
          const expected = Math.ceil((interval - 2) / vsyncMs) * vsyncMs;
          if (gov.frame(now - lastDraw, expected, gpuMs)) resizeRenderer();
        }
        gpuTimer?.begin();
        drawFrame(now);
        gpuTimer?.end();
        lastDraw = now;
      }

      if (canAnimate() && !isAsleep(performance.now())) {
        rafId = window.requestAnimationFrame(tick);
      }
    };

    const wake = (ms = 1200) => {
      wakeUntil = Math.max(wakeUntil, performance.now() + ms);
      if (rafId === null && canAnimate()) {
        rafId = window.requestAnimationFrame(tick);
      }
    };

    const syncConfig = () => {
      perf.sumMs = 0;
      perf.frames = 0;
      quality().resetWindow();
      resizeRenderer();
      lastDraw = 0;
      wake(1400);
    };

    engineRef.current = { syncConfig, wake };
    resizeRenderer();

    const ingestSpec = (m: SpectrumMessage) => {
      if (Array.isArray(m.levels) && m.levels.length > 0) {
        lastRawSpec = m;
        liveTime = performance.now();
        lastSignal = liveTime;
        wake(600);
      }
    };
    const last = getLastSpectrum() ?? saved?.lastRawSpec ?? null;
    if (last) ingestSpec(last);
    const unsubSpec = subscribeSpectrum(ingestSpec);

    const onVis = () => {
      if (document.hidden) {
        stopLoop();
        lastDraw = 0;
        lastStep = 0;
      } else {
        resizeRenderer();
        wake(1200);
      }
    };
    document.addEventListener("visibilitychange", onVis);

    const ro =
      typeof ResizeObserver !== "undefined"
        ? new ResizeObserver(() => {
            resizeRenderer();
            wake(800);
          })
        : null;
    ro?.observe(canvas);

    const mountedFullscreen = fullscreen;
    wake(1400);

    return () => {
      preservedRef.current = {
        history,
        notes,
        lastRawSpec,
        liveTime,
        lastSignal,
        simTimeSec,
      };
      stopLoop();
      unsubSpec();
      document.removeEventListener("visibilitychange", onVis);
      ro?.disconnect();
      tube.dispose();
      tunnel.dispose();
      funnel.dispose();
      pearls.dispose();
      pearltube.dispose();
      labelLayer?.dispose();
      glow?.dispose();
      gpuTimer?.dispose();
      renderer.dispose?.();
      if (!canvas.isConnected || fullscreenRef.current !== mountedFullscreen) {
        renderer.forceContextLoss?.();
      }
      engineRef.current = null;
    };
  }, [threeLoaded, fullscreen]);

  // Konfiguráció- vagy látványváltáskor frissítés
  useEffect(() => {
    engineRef.current?.syncConfig();
  }, [visual, occluded, wfLevel, wsConnected, reducedMotion]);

  const kindOptions = VISUAL_KINDS.map((k) => ({
    value: k,
    label: t(`vis.kind.${k}`),
    testId: `btn-vis-kind-${k}`,
  }));

  return (
    <div
      className="flex flex-col gap-2 h-full min-h-0"
      data-testid="visual-stage"
      data-visual-kind={active}
      data-visual-palette={activePalette}
      data-reduced-motion={reducedMotion ? "true" : "false"}
    >
      {/* Eszköztár: öt látvány szegmensben (keskenyen választólista), színválasztó, Beállítások, Teljes képernyő */}
      <div className="flex items-center gap-2 flex-wrap aq-vis-toolbar">
        <SegmentedControl
          className="aq-vis-kind-seg"
          ariaLabel={t("vis.tab")}
          value={active}
          onChange={setVisualActive}
          options={kindOptions}
        />

        <select
          className="aq-select aq-vis-kind-select"
          value={active}
          onChange={(e) => setVisualActive(e.target.value as VisualKind)}
          aria-label={t("vis.tab")}
          data-testid="select-vis-kind"
        >
          {VISUAL_KINDS.map((k) => (
            <option key={k} value={k}>
              {t(`vis.kind.${k}`)}
            </option>
          ))}
        </select>

        {/* Színválasztó (hat színvilág, kis színsávval) */}
        <Popover.Root open={paletteOpen} onOpenChange={setPaletteOpen}>
          <Popover.Trigger
            className="aq-btn aq-vis-pal-btn"
            aria-label={t("vis.palette")}
            title={t("vis.palette")}
            data-testid="btn-vis-palette"
          >
            <span
              className="aq-vis-swatch"
              style={{ background: paletteGradientCss(activePalette) }}
              aria-hidden="true"
            />
            <span>{t(getPaletteDef(activePalette).labelKey)}</span>
            <ChevronDown size={13} aria-hidden="true" className="opacity-70" />
          </Popover.Trigger>
          <Popover.Portal>
            <Popover.Positioner className="aq-popover-positioner" sideOffset={6} align="start">
              <Popover.Popup className="aq-popover-panel p-1.5 min-w-[190px] flex flex-col gap-0.5">
                {VISUAL_PALETTES.map((pal) => (
                  <button
                    key={pal.id}
                    type="button"
                    className="aq-btn aq-btn-ghost justify-start w-full"
                    aria-pressed={pal.id === activePalette}
                    onClick={() => {
                      setVisualPalette(active, pal.id);
                      setPaletteOpen(false);
                    }}
                    data-testid={`btn-vis-pal-${pal.id}`}
                  >
                    <span
                      className="aq-vis-swatch"
                      style={{ background: paletteGradientCss(pal.id) }}
                      aria-hidden="true"
                    />
                    <span>{t(pal.labelKey)}</span>
                  </button>
                ))}
              </Popover.Popup>
            </Popover.Positioner>
          </Popover.Portal>
        </Popover.Root>

        {/* Látványonkénti beállítások Popover */}
        <Popover.Root>
          <Popover.Trigger className="aq-btn aq-btn-ghost" data-testid="btn-vis-settings">
            <SlidersHorizontal size={13} aria-hidden="true" />
            <span>{t("nav.settings")}</span>
          </Popover.Trigger>
          <Popover.Portal>
            <Popover.Positioner className="aq-popover-positioner" sideOffset={6} align="start">
              <Popover.Popup
                className="aq-popover-panel p-3.5 flex flex-col gap-3 min-w-[275px] max-w-[310px]"
                data-testid="vis-settings-popup"
              >
                <div className="text-[13px] font-semibold text-ink">
                  {t(`vis.settings.${active}`)}
                </div>

                {active === "tunnel" && (
                  <>
                    <div className="flex flex-col gap-1.5">
                      <span className="text-[12px] text-ink-muted">{t("vis.tunnel.dir")}</span>
                      <SegmentedControl
                        className="aq-seg-full"
                        ariaLabel={t("vis.tunnel.dir")}
                        value={visual.tunnelDirection}
                        onChange={(v) => setVisualOption({ tunnelDirection: v as TunnelDirection })}
                        options={[
                          { value: "toward", label: t("vis.tunnel.toward"), testId: "btn-vis-dir-toward" },
                          { value: "away", label: t("vis.tunnel.away"), testId: "btn-vis-dir-away" },
                        ]}
                      />
                    </div>

                    <div className="flex flex-col gap-1.5">
                      <span className="text-[12px] text-ink-muted">{t("vis.tunnel.motion")}</span>
                      <SegmentedControl
                        className="aq-seg-full"
                        ariaLabel={t("vis.tunnel.motion")}
                        value={visual.tunnelMotion}
                        onChange={(v) => setVisualOption({ tunnelMotion: v as TunnelMotion })}
                        options={[
                          { value: "calm", label: t("vis.tunnel.calm"), testId: "btn-vis-motion-calm" },
                          { value: "lively", label: t("vis.tunnel.lively"), testId: "btn-vis-motion-lively" },
                        ]}
                      />
                      <p className="m-0 text-[11px] leading-snug text-ink-muted">
                        {t("vis.tunnel.calmNote")}
                      </p>
                    </div>

                    <label className="flex flex-col gap-1.5 text-[12px] text-ink-muted">
                      <span className="flex items-center justify-between gap-2">
                        <span>{t("vis.speed")}</span>
                        <span className="text-accent-text font-medium">
                          {t(speedTextKey(visual.tunnelSpeed))}
                        </span>
                      </span>
                      <input
                        type="range"
                        min={0.5}
                        max={2.0}
                        step={0.1}
                        value={visual.tunnelSpeed}
                        onChange={(e) => setVisualOption({ tunnelSpeed: Number(e.target.value) })}
                        className="aq-range aq-vis-range"
                        {...resetVisual("tunnelSpeed", (v) => t(speedTextKey(v)))}
                        data-testid="slider-vis-tunnel-speed"
                      />
                    </label>
                  </>
                )}

                {(active === "tube" || active === "pearltube") && (
                  <>
                    <label className="flex flex-col gap-1.5 text-[12px] text-ink-muted">
                      <span className="flex items-center justify-between gap-2">
                        <span>{t("vis.diameter")}</span>
                        <span className="font-mono tabular-nums text-accent-text font-medium">
                          {Math.round((active === "tube" ? visual.tubeDiameter : visual.pearltubeDiameter) * 100)}%
                        </span>
                      </span>
                      <input
                        type="range"
                        min={0.6}
                        max={2}
                        step={0.05}
                        value={active === "tube" ? visual.tubeDiameter : visual.pearltubeDiameter}
                        onChange={(e) =>
                          active === "tube"
                            ? setVisualOption({ tubeDiameter: Number(e.target.value) })
                            : setVisualOption({ pearltubeDiameter: Number(e.target.value) })
                        }
                        className="aq-range aq-vis-range"
                        {...resetVisual(active === "tube" ? "tubeDiameter" : "pearltubeDiameter", (v) => `${Math.round(v * 100)}%`)}
                        data-testid="slider-vis-diameter"
                      />
                    </label>

                    <div className="flex flex-col gap-1.5">
                      <span className="flex items-center justify-between gap-2 text-[12px] text-ink-muted">
                        <span>{t("vis.turnMode")}</span>
                        {visual.turnByBeat && (
                          <span className="font-mono tabular-nums text-accent-text font-medium" data-testid="vis-bpm">
                            {bpm > 0 ? `${bpm} BPM` : "– BPM"}
                          </span>
                        )}
                      </span>
                      <SegmentedControl
                        className="aq-seg-full"
                        ariaLabel={t("vis.turnMode")}
                        value={visual.turnByBeat ? "beat" : "time"}
                        onChange={(v) => setVisualOption({ turnByBeat: v === "beat" })}
                        options={[
                          { value: "beat", label: t("vis.turnMode.beat"), testId: "btn-vis-turn-beat" },
                          { value: "time", label: t("vis.turnMode.time"), testId: "btn-vis-turn-time" },
                        ]}
                      />
                      {visual.turnByBeat && (
                        <p className="m-0 text-[11px] leading-snug text-ink-muted">{t("vis.turnBeatNote")}</p>
                      )}
                    </div>

                    <label className="flex flex-col gap-1.5 text-[12px] text-ink-muted">
                      <span className="flex items-center justify-between gap-2">
                        <span>{t("vis.turnSec")}</span>
                        <span className="font-mono tabular-nums text-accent-text font-medium">
                          {t("vis.turnSecVal", { n: active === "tube" ? visual.tubeTurnSec : visual.pearltubeTurnSec })}
                        </span>
                      </span>
                      <input
                        type="range"
                        min={4}
                        max={20}
                        step={1}
                        value={active === "tube" ? visual.tubeTurnSec : visual.pearltubeTurnSec}
                        onChange={(e) =>
                          active === "tube"
                            ? setVisualOption({ tubeTurnSec: Number(e.target.value) })
                            : setVisualOption({ pearltubeTurnSec: Number(e.target.value) })
                        }
                        className="aq-range aq-vis-range"
                        {...resetVisual(active === "tube" ? "tubeTurnSec" : "pearltubeTurnSec", (n) => t("vis.turnSecVal", { n }))}
                        data-testid="slider-vis-turn-sec"
                      />
                    </label>
                  </>
                )}

                {(active === "funnel" || active === "pearls") && (
                  <label className="flex flex-col gap-1.5 text-[12px] text-ink-muted">
                    <span className="flex items-center justify-between gap-2">
                      <span>{t("vis.speed")}</span>
                      <span className="text-accent-text font-medium">
                        {t(speedTextKey(active === "funnel" ? visual.funnelSpeed : visual.pearlsSpeed))}
                      </span>
                    </span>
                    <input
                      type="range"
                      min={0.5}
                      max={2.0}
                      step={0.1}
                      value={active === "funnel" ? visual.funnelSpeed : visual.pearlsSpeed}
                      onChange={(e) =>
                        active === "funnel"
                          ? setVisualOption({ funnelSpeed: Number(e.target.value) })
                          : setVisualOption({ pearlsSpeed: Number(e.target.value) })
                      }
                      className="aq-range aq-vis-range"
                      {...resetVisual(active === "funnel" ? "funnelSpeed" : "pearlsSpeed", (v) => t(speedTextKey(v)))}
                      data-testid="slider-vis-speed"
                    />
                  </label>
                )}
                {/* Ugyanaz a mentett minőségi fokozat, mint a 3D vízesésnél */}
                <div className="flex flex-col gap-1.5">
                  <label className="flex flex-col gap-1.5 text-[12px] text-ink-muted">
                    <span>{t("vis.level")}</span>
                    <select
                      className="aq-select"
                      value={wfLevel}
                      onChange={(e) => setWfOption({ wfLevel: Number(e.target.value) as 1 | 2 | 3 | 4 })}
                      data-testid="select-vis-level"
                    >
                      <option value={1}>{t("vis.lv1")}</option>
                      <option value={2}>{t("wf.lv2")}</option>
                      <option value={3}>{t("wf.lv3")}</option>
                      <option value={4}>{t("wf.lv4")}</option>
                    </select>
                  </label>
                  <p className="m-0 text-[11px] leading-snug text-ink-muted">{t("vis.levelNote")}</p>
                </div>

                <button
                  type="button"
                  className="aq-btn aq-btn-ghost justify-start"
                  onClick={() => {
                    viewRef.current = null;
                    saveView(active, DEFAULT_VISUAL_VIEWS[active]);
                  }}
                  data-testid="btn-vis-view-reset"
                >
                  <RotateCcw size={13} aria-hidden="true" />
                  <span>{t("vis.viewReset")}</span>
                </button>
              </Popover.Popup>
            </Popover.Positioner>
          </Popover.Portal>
        </Popover.Root>

        {/* Jobb oldal: Teljes képernyő */}
        <div className="ms-auto flex items-center gap-2">
          <button
            ref={fsBtnRef}
            type="button"
            className="aq-analog-fs-btn"
            title={t("analog.fullscreen.enterTitle")}
            onClick={openFullscreen}
            data-testid="btn-vis-fullscreen"
          >
            <Maximize2 size={13} aria-hidden="true" />
            <span>{t("analog.fullscreen.enter")}</span>
          </button>
        </div>
      </div>

      {/* 3D vászonkonténer */}
      {fullscreen ? (
        <div
          dir="ltr"
          className="relative flex-1 min-h-[160px] w-full rounded-md border border-border bg-surface-0 overflow-hidden"
          data-testid="visual-inline-placeholder"
        />
      ) : (
        <div
          dir="ltr"
          className="relative flex-1 min-h-[160px] w-full rounded-md border border-border bg-surface-0 overflow-hidden"
          style={{ background: DARK_STAGE_BG }}
          onDoubleClick={openFullscreen}
          data-testid="visual-canvas-host"
        >
          {!webglAvailable && (
            <div
              className="absolute inset-0 flex items-center justify-center p-4 text-center text-[13px] text-ink-muted"
              data-testid="visual-no-webgl"
            >
              {t("vis.noWebgl")}
            </div>
          )}

          <canvas
            key="vis-inline"
            ref={canvasRef}
            className={`aq-vis-canvas block w-full h-full ${webglAvailable ? "" : "hidden"}`}
            tabIndex={0}
            role="img"
            aria-label={`${t(`vis.kind.${active}`)}. ${t("vis.viewHint")}`}
            title={t("vis.viewHint")}
            data-testid="visual-canvas"
          />

          {showMonoFallback && (
            <div
              className="pointer-events-none absolute left-3 bottom-3 rounded-[var(--r-ctl)] border border-border bg-surface-1/90 px-2.5 py-1 text-[11px] text-ink-muted"
              data-testid="visual-mono-fallback"
            >
              {t("vis.monoFallback")}
            </div>
          )}
        </div>
      )}

      {fullscreen && (
        <StageFullscreen
          dialogLabel={t("vis.fullscreen.dialogLabel")}
          dialogTestId="visual-fullscreen"
          dialogClassName="aq-wf-fs"
          barTestIdPrefix="vis-fs"
          exitBtnTestId="btn-vis-fs-exit"
          t={t}
          onClose={closeFullscreen}
        >
          {({ exit }) => (
            <div
              dir="ltr"
              className="aq-wf-fs-stage"
              style={{ background: DARK_STAGE_BG }}
              onDoubleClick={exit}
              data-testid="visual-fs-stage"
            >
              <canvas
                key="vis-fs"
                ref={canvasRef}
                className={`aq-vis-canvas block w-full h-full ${webglAvailable ? "" : "hidden"}`}
            tabIndex={0}
            role="img"
            aria-label={`${t(`vis.kind.${active}`)}. ${t("vis.viewHint")}`}
            title={t("vis.viewHint")}
                data-testid="visual-canvas"
              />
              {showMonoFallback && (
                <div
                  className="pointer-events-none absolute left-4 bottom-20 rounded-[var(--r-ctl)] border border-border bg-surface-1/90 px-2.5 py-1 text-[11px] text-ink-muted"
                  data-testid="visual-mono-fallback"
                >
                  {t("vis.monoFallback")}
                </div>
              )}
            </div>
          )}
        </StageFullscreen>
      )}
    </div>
  );
}
