/**
 * 1 · Időcső 3D rajzoló (látványterv idocso() átirata Three.js alá).
 * Hosszában a frekvencia (30 Hz – 16 kHz), körben az elmúlt 4–12 másodperc.
 * Képkockánként nulla memóriafoglalás: előre foglalt BufferAttribute pufferek.
 */
import type { ThreeRuntime } from "@/dsp/threeLoader";
import { paletteInput, samplePaletteInto } from "./palettes";
import { VIS_BINS, VIS_F_MAX, VIS_F_MIN, type VisualHistoryRing } from "./spectrumAdapter";
import type { VisualPaletteId } from "./types";

const MAX_RINGS = 110;
const RIB_STEP = 4;
const RIB_COUNT = Math.ceil(VIS_BINS / RIB_STEP);
// Szegmensszámok: gyűrűnként (VIS_BINS - 1) + hosszanti szálak (MAX_RINGS - 1) * RIB_COUNT
const MAX_SEGMENTS = MAX_RINGS * (VIS_BINS - 1) + (MAX_RINGS - 1) * RIB_COUNT;

export interface TubeDrawParams {
  history: VisualHistoryRing;
  palette: VisualPaletteId;
  timeSec: number;
  turnSec: number;
  /** Fényerő-szorzó (Időcső: 1.0, Gyöngycső alapjaként: 0.42) */
  dimFactor: number;
  /** Globális villogásgátolt fényerő (CalmBrightnessLimiter) */
  calmGain: number;
  reducedMotion: boolean;
  /** Összeadódó fény (VisualGlow) */
  hdr: boolean;
  /** Másodpercenként hány szelet kerül a history-ba (jellemzően 30 vagy 60) */
  stepsPerSec: number;
}

/** Előre számított csővégek szűkítése (látványterv: min(1, min(u/0.10, (1-u)/0.16))^0.7). */
export const TUBE_END_TAPER: Float32Array = (() => {
  const arr = new Float32Array(VIS_BINS);
  for (let i = 0; i < VIS_BINS; i++) {
    const u = i / (VIS_BINS - 1);
    const edge = Math.min(1, Math.min(u / 0.1, (1 - u) / 0.16));
    arr[i] = Math.pow(Math.max(0, edge), 0.7);
  }
  return arr;
})();

/** A cső sugara adott normalizált frekvencián és spektrumszinten (a Gyöngycső is használja). */
export function tubeRadiusAt(u: number, level: number): number {
  const edge = Math.min(1, Math.min(u / 0.1, (1 - u) / 0.16));
  const taper = Math.pow(Math.max(0, edge), 0.7);
  return 0.1 + (0.26 + 1.22 * level) * taper;
}

/** A cső forgási szögei (yaw, pitch) adott időpontban; csökkentett mozgásnál álló. */
export function tubeAngles(timeSec: number, reducedMotion: boolean): { yaw: number; pitch: number } {
  if (reducedMotion) return { yaw: -0.1, pitch: -0.3 };
  return {
    yaw: 0.3 * Math.sin(timeSec * 0.42) - 0.1,
    pitch: -0.3 + 0.07 * Math.sin(timeSec * 0.31),
  };
}

/** A cső alatti frekvenciafeliratok helye (Hz), a csővel együtt fordulva. */
export const TUBE_LABEL_HZ = [50, 200, 1000, 4000, 12000] as const;

export function tubeLabelPoint(hz: number, timeSec: number, reducedMotion: boolean, out: Float32Array): void {
  const { yaw, pitch } = tubeAngles(timeSec, reducedMotion);
  const x0 = (Math.log(hz / VIS_F_MIN) / Math.log(VIS_F_MAX / VIS_F_MIN) - 0.5) * 6.6;
  const z1 = -x0 * Math.sin(yaw);
  out[0] = x0 * Math.cos(yaw);
  out[1] = -1.72 * Math.cos(pitch) - z1 * Math.sin(pitch);
  out[2] = 1.72 * Math.sin(pitch) - z1 * Math.cos(pitch);
}

export class TubeRenderer {
  readonly group: any;
  private readonly geometry: any;
  private readonly material: any;
  private readonly lines: any;
  private readonly posArr: Float32Array;
  private readonly colArr: Float32Array;
  private readonly gridX: Float32Array;
  private readonly gridY: Float32Array;
  private readonly gridZ: Float32Array;
  private readonly gridR: Float32Array;
  private readonly gridG: Float32Array;
  private readonly gridB: Float32Array;
  private readonly tmpRgb = new Float32Array(3);

  constructor(THREE: ThreeRuntime) {
    this.posArr = new Float32Array(MAX_SEGMENTS * 2 * 3);
    this.colArr = new Float32Array(MAX_SEGMENTS * 2 * 3);
    this.gridX = new Float32Array(MAX_RINGS * VIS_BINS);
    this.gridY = new Float32Array(MAX_RINGS * VIS_BINS);
    this.gridZ = new Float32Array(MAX_RINGS * VIS_BINS);
    this.gridR = new Float32Array(MAX_RINGS * VIS_BINS);
    this.gridG = new Float32Array(MAX_RINGS * VIS_BINS);
    this.gridB = new Float32Array(MAX_RINGS * VIS_BINS);

    this.geometry = new THREE.BufferGeometry();
    this.geometry.setAttribute("position", new THREE.BufferAttribute(this.posArr, 3));
    this.geometry.setAttribute("color", new THREE.BufferAttribute(this.colArr, 3));
    this.material = new THREE.LineBasicMaterial({
      vertexColors: true,
      transparent: true,
      opacity: 0.92,
      depthWrite: false,
      blending: (THREE as any).AdditiveBlending ?? 2,
    });
    this.lines = new THREE.LineSegments(this.geometry, this.material);
    this.lines.frustumCulled = false;

    const GroupCtor = (THREE as any).Group ?? (THREE as any).Object3D;
    this.group = GroupCtor ? new GroupCtor() : this.lines;
    if (this.group !== this.lines) this.group.add(this.lines);
  }

  update(p: TubeDrawParams): void {
    const rings = Math.min(MAX_RINGS, Math.max(48, Math.round(26 * Math.pow(p.turnSec, 0.82) * 1.15)));
    const totalSteps = p.turnSec * p.stepsPerSec;
    const { yaw, pitch } = tubeAngles(p.timeSec, p.reducedMotion);
    const cy = Math.cos(yaw);
    const sy = Math.sin(yaw);
    const cp = Math.cos(pitch);
    const sp = Math.sin(pitch);

    const baseGain = p.dimFactor * p.calmGain * (p.hdr ? 1 : 1.55);
    this.material.opacity = p.hdr ? 1 : 0.92;

    for (let m = 0; m < rings; m++) {
      const t = m / rings;
      const ageSteps = t * totalSteps;
      const th = Math.PI * 0.62 - t * 2 * Math.PI * 0.965;
      const sinTh = Math.sin(th);
      const cosTh = Math.cos(th);
      const ageFade = 1 - 0.62 * t;
      const rowOff = m * VIS_BINS;

      for (let b = 0; b < VIS_BINS; b++) {
        const s = p.history.sampleChannel("mono", ageSteps, b);
        const u = b / (VIS_BINS - 1);
        const r = 0.1 + (0.26 + 1.22 * s) * TUBE_END_TAPER[b]!;
        const px0 = (u - 0.5) * 6.6;
        const py0 = r * sinTh;
        const pz0 = -r * cosTh;

        // Forgatás (yaw, majd pitch), mint a látványterv forg() függvényében
        const x1 = px0 * cy + pz0 * sy;
        const z1 = -px0 * sy + pz0 * cy;
        const y2 = py0 * cp - z1 * sp;
        const z2 = py0 * sp + z1 * cp;

        const idx = rowOff + b;
        this.gridX[idx] = x1;
        this.gridY[idx] = y2;
        this.gridZ[idx] = -z2; // Three.js kamera +Z felől néz -Z irányba

        // Mélységi közelítés + szín
        const camDist = z2 + 7.2;
        const near = p.hdr
          ? Math.pow(Math.max(0.1, Math.min(1, (8.6 - camDist) / 2.7)), 1.6)
          : Math.pow(Math.max(0.18, Math.min(1, (8.8 - camDist) / 2.7)), 1.35);
        const intensity = near * ageFade * (p.hdr ? 0.26 + 1.25 * s : 0.34 + 1.35 * s) * baseGain;
        samplePaletteInto(p.palette, paletteInput(p.palette, s, u), this.tmpRgb, 0, intensity, p.hdr);
        let cr = this.tmpRgb[0]!;
        let cg = this.tmpRgb[1]!;
        let cb = this.tmpRgb[2]!;
        if (m === 0 && p.hdr) {
          const now = 0.55 * (0.25 + s) * p.calmGain;
          cr = cr * 2 + now;
          cg = cg * 2 + now;
          cb = cb * 2 + now;
        } else if (m === 0) {
          // A mostani pillanat élesebb kiemelése
          const nowBoost = (0.35 + 0.55 * s) * baseGain;
          cr = Math.min(1, cr * 1.45 + nowBoost);
          cg = Math.min(1, cg * 1.45 + nowBoost);
          cb = Math.min(1, cb * 1.45 + nowBoost);
        }
        this.gridR[idx] = cr;
        this.gridG[idx] = cg;
        this.gridB[idx] = cb;
      }
    }

    // Szegmensek másolása az előre foglalt pufferbe
    let ptr = 0;
    // 1. Gyűrűk (frekvencia mentén)
    for (let m = 0; m < rings; m++) {
      const rowOff = m * VIS_BINS;
      for (let b = 0; b < VIS_BINS - 1; b++) {
        const a = rowOff + b;
        const c = a + 1;
        this.posArr[ptr] = this.gridX[a]!;
        this.posArr[ptr + 1] = this.gridY[a]!;
        this.posArr[ptr + 2] = this.gridZ[a]!;
        this.posArr[ptr + 3] = this.gridX[c]!;
        this.posArr[ptr + 4] = this.gridY[c]!;
        this.posArr[ptr + 5] = this.gridZ[c]!;

        this.colArr[ptr] = this.gridR[a]!;
        this.colArr[ptr + 1] = this.gridG[a]!;
        this.colArr[ptr + 2] = this.gridB[a]!;
        this.colArr[ptr + 3] = this.gridR[c]!;
        this.colArr[ptr + 4] = this.gridG[c]!;
        this.colArr[ptr + 5] = this.gridB[c]!;
        ptr += 6;
      }
    }
    // 2. Hosszanti szálak minden RIB_STEP. sávnál
    for (let m = 0; m < rings - 1; m++) {
      const r0 = m * VIS_BINS;
      const r1 = (m + 1) * VIS_BINS;
      for (let b = 0; b < VIS_BINS; b += RIB_STEP) {
        const a = r0 + b;
        const c = r1 + b;
        this.posArr[ptr] = this.gridX[a]!;
        this.posArr[ptr + 1] = this.gridY[a]!;
        this.posArr[ptr + 2] = this.gridZ[a]!;
        this.posArr[ptr + 3] = this.gridX[c]!;
        this.posArr[ptr + 4] = this.gridY[c]!;
        this.posArr[ptr + 5] = this.gridZ[c]!;

        this.colArr[ptr] = this.gridR[a]! * 0.55;
        this.colArr[ptr + 1] = this.gridG[a]! * 0.55;
        this.colArr[ptr + 2] = this.gridB[a]! * 0.55;
        this.colArr[ptr + 3] = this.gridR[c]! * 0.55;
        this.colArr[ptr + 4] = this.gridG[c]! * 0.55;
        this.colArr[ptr + 5] = this.gridB[c]! * 0.55;
        ptr += 6;
      }
    }

    this.geometry.setDrawRange(0, ptr / 3);
    this.geometry.attributes.position.needsUpdate = true;
    this.geometry.attributes.color.needsUpdate = true;
  }

  dispose(): void {
    this.geometry.dispose?.();
    this.material.dispose?.();
  }
}
