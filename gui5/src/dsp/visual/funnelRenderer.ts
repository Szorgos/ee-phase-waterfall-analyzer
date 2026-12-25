/**
 * 3 · Tölcsér 3D rajzoló (látványterv tolcser() átirata Three.js alá).
 * - A hang a tölcsér torkából indul, és a pereme felé hullámzik.
 * - Körben a frekvencia (alul mély, felül magas); bal fél = bal csatorna, jobb fél = jobb csatorna.
 */
import type { ThreeRuntime } from "@/dsp/threeLoader";
import { paletteInput, samplePaletteInto } from "./palettes";
import {
  fillRingSlice,
  RING_COS,
  RING_POINTS,
  RING_SIN,
  RING_U,
  type VisualHistoryRing,
} from "./spectrumAdapter";
import type { VisualPaletteId, VisualView } from "./types";

/** A tölcsér hossza szeletben, alapsebességnél; lassabb mozgásnál több gyűrű fér rá */
const SPAN = 73;
const RINGS = 2 * SPAN + 1;
const RIB_STEP = 6;
const RIB_COUNT = Math.ceil(RING_POINTS / RIB_STEP);
const MAX_SEGMENTS = RINGS * RING_POINTS + (RINGS - 1) * RIB_COUNT;

export interface FunnelDrawParams {
  history: VisualHistoryRing;
  palette: VisualPaletteId;
  view: VisualView;
  speed: number;
  calmGain: number;
  reducedMotion: boolean;
  /** Összeadódó fény (VisualGlow) */
  hdr: boolean;
  lineGain: number;
}

export class FunnelRenderer {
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
  private readonly ringBuf = new Float32Array(RING_POINTS);
  private readonly tmpRgb = new Float32Array(3);
  private readonly rimRgb = new Float32Array(3);

  constructor(THREE: ThreeRuntime) {
    this.posArr = new Float32Array(MAX_SEGMENTS * 2 * 3);
    this.colArr = new Float32Array(MAX_SEGMENTS * 2 * 3);
    this.gridX = new Float32Array(RINGS * RING_POINTS);
    this.gridY = new Float32Array(RINGS * RING_POINTS);
    this.gridZ = new Float32Array(RINGS * RING_POINTS);
    this.gridR = new Float32Array(RINGS * RING_POINTS);
    this.gridG = new Float32Array(RINGS * RING_POINTS);
    this.gridB = new Float32Array(RINGS * RING_POINTS);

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

  update(p: FunnelDrawParams): void {
    const rawL = p.history.rawLeft();
    const rawR = p.history.rawRight();
    const pulse = p.history.bassPulse();

    const { yaw, pitch } = p.view;
    const lineGain = p.hdr ? p.lineGain : 1;
    const cy = Math.cos(yaw);
    const sy = Math.sin(yaw);
    const cp = Math.cos(pitch);
    const sp = Math.sin(pitch);

    this.material.opacity = p.hdr ? 1 : 0.92;
    samplePaletteInto(p.palette, 0.55, this.rimRgb, 0, (p.hdr ? 0.55 * lineGain : 1.07) * p.calmGain, p.hdr);

    // Minden gyűrű pontosan egy szelet, és a helye áll: a hang halad végig rajtuk, így a kész rajz nem villog
    const speed = Math.max(0.5, p.speed);
    const rings = Math.min(RINGS, Math.ceil(SPAN / speed) + 1);
    const density = p.hdr ? Math.min(1, speed) : 1;

    for (let k = 0; k < rings; k++) {
      const ageIdx = p.reducedMotion ? 0 : k;
      const q = Math.min(1, (k * speed) / SPAN);
      const off = p.history.sliceOffset(Math.min(p.history.capacity - 1, ageIdx));
      fillRingSlice(rawL, off, rawR, off, this.ringBuf);

      const baseRad = (0.1 + 1.62 * Math.pow(q, 2.5) + 0.16 * q) * (1 + 0.05 * pulse);
      const waveScale = 0.16 + 0.55 * Math.pow(q, 1.3);
      const pz0 = 2.7 - 5.1 * q;
      const rowOff = k * RING_POINTS;

      for (let i = 0; i < RING_POINTS; i++) {
        const s = this.ringBuf[i]!;
        const rad = baseRad + s * waveScale;
        const px0 = rad * RING_COS[i]!;
        const py0 = rad * RING_SIN[i]!;

        const x1 = px0 * cy + pz0 * sy + 0.62;
        const z1 = -px0 * sy + pz0 * cy;
        const y2 = py0 * cp - z1 * sp;
        const z2 = py0 * sp + z1 * cp;

        const idx = rowOff + i;
        this.gridX[idx] = x1;
        this.gridY[idx] = y2;
        this.gridZ[idx] = -z2;

        const camDist = z2 + 7.4;
        const near = Math.pow(Math.max(0.16, Math.min(1, (9.6 - camDist) / 5.2)), 1.1);
        const level = p.hdr ? (0.18 + 1.3 * s) * (1 - 0.35 * q) * 1.1 : (0.26 + 1.4 * s) * (1 - 0.32 * q) * 1.9;
        const intensity = near * level * density * p.calmGain * lineGain;
        samplePaletteInto(p.palette, paletteInput(p.palette, s, RING_U[i]!), this.tmpRgb, 0, intensity, p.hdr);
        let cr = this.tmpRgb[0]!;
        let cg = this.tmpRgb[1]!;
        let cb = this.tmpRgb[2]!;
        if (k === rings - 1) {
          cr += this.rimRgb[0]!;
          cg += this.rimRgb[1]!;
          cb += this.rimRgb[2]!;
        }
        this.gridR[idx] = cr;
        this.gridG[idx] = cg;
        this.gridB[idx] = cb;
      }
    }

    let ptr = 0;
    for (let k = 0; k < rings; k++) {
      const rowOff = k * RING_POINTS;
      for (let i = 0; i < RING_POINTS; i++) {
        const a = rowOff + i;
        const c = rowOff + ((i + 1) % RING_POINTS);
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
    for (let k = 0; k < rings - 1; k++) {
      const r0 = k * RING_POINTS;
      const r1 = (k + 1) * RING_POINTS;
      for (let i = 0; i < RING_POINTS; i += RIB_STEP) {
        const a = r0 + i;
        const c = r1 + i;
        this.posArr[ptr] = this.gridX[a]!;
        this.posArr[ptr + 1] = this.gridY[a]!;
        this.posArr[ptr + 2] = this.gridZ[a]!;
        this.posArr[ptr + 3] = this.gridX[c]!;
        this.posArr[ptr + 4] = this.gridY[c]!;
        this.posArr[ptr + 5] = this.gridZ[c]!;

        this.colArr[ptr] = this.gridR[a]! * 0.8;
        this.colArr[ptr + 1] = this.gridG[a]! * 0.8;
        this.colArr[ptr + 2] = this.gridB[a]! * 0.8;
        this.colArr[ptr + 3] = this.gridR[c]! * 0.8;
        this.colArr[ptr + 4] = this.gridG[c]! * 0.8;
        this.colArr[ptr + 5] = this.gridB[c]! * 0.8;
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
