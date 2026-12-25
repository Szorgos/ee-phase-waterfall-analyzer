/**
 * 2 · Alagút 3D rajzoló (látványterv alagut() és alagut_nyugodt() átirata Three.js alá).
 * - Körben a frekvencia: alul a mély, felül a magas; bal fél = bal csatorna, jobb fél = jobb csatorna.
 * - Irány: „Szembe jön” (alap) vagy „Távolodik”.
 * - Mozgás: „Nyugodt” (alap: nem imbolyog, a kép közepe áll) vagy „Élénk” (enyhén kanyargó alagút).
 * - Csökkentett mozgásnál nincs imbolygás és alagútmozgás, csak az alak követi a zenét.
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
import type { TunnelDirection, TunnelMotion, VisualPaletteId } from "./types";

const MAX_RINGS = 224;
const RIB_STEP = 6;
const RIB_COUNT = Math.ceil(RING_POINTS / RIB_STEP);
const MAX_SEGMENTS = MAX_RINGS * RING_POINTS + (MAX_RINGS - 1) * RIB_COUNT;

export interface TunnelDrawParams {
  history: VisualHistoryRing;
  palette: VisualPaletteId;
  timeSec: number;
  direction: TunnelDirection;
  motion: TunnelMotion;
  speed: number;
  calmGain: number;
  reducedMotion: boolean;
  /** Összeadódó fény (VisualGlow) */
  hdr: boolean;
  lineGain: number;
}

export class TunnelRenderer {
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

  constructor(THREE: ThreeRuntime) {
    this.posArr = new Float32Array(MAX_SEGMENTS * 2 * 3);
    this.colArr = new Float32Array(MAX_SEGMENTS * 2 * 3);
    this.gridX = new Float32Array(MAX_RINGS * RING_POINTS);
    this.gridY = new Float32Array(MAX_RINGS * RING_POINTS);
    this.gridZ = new Float32Array(MAX_RINGS * RING_POINTS);
    this.gridR = new Float32Array(MAX_RINGS * RING_POINTS);
    this.gridG = new Float32Array(MAX_RINGS * RING_POINTS);
    this.gridB = new Float32Array(MAX_RINGS * RING_POINTS);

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

  update(p: TunnelDrawParams): void {
    const lively = p.motion === "lively" && !p.reducedMotion;
    /** Az alagút hossza szeletben, alapsebességnél */
    const span = lively ? 96 : 112;
    // Minden gyűrű pontosan egy szelet, és a helye áll: a hang halad végig rajtuk, így a kész rajz nem villog
    const speed = Math.max(0.5, p.speed);
    const rings = Math.min(MAX_RINGS, Math.ceil(span / speed));
    const density = p.hdr ? Math.min(1, speed) : 1;
    const rawL = p.history.rawLeft();
    const rawR = p.history.rawRight();

    const roll = lively ? 0.12 * Math.sin(p.timeSec * 0.21 * p.speed) : 0;
    const cr = Math.cos(roll);
    const sr = Math.sin(roll);
    this.material.opacity = p.hdr ? 1 : 0.92;

    for (let k = 0; k < rings; k++) {
      // Csökkentett mozgásnál nincs alagútmozgás: a legfrissebb (0.) szelet jelenik meg finom mélységi csillapítással
      const ageIdx = p.reducedMotion ? 0 : k;
      const along = Math.min(0.9999, (k * speed) / span);
      const q = p.direction === "toward" && !p.reducedMotion ? 1 - along : along;
      const off = p.history.sliceOffset(Math.min(p.history.capacity - 1, ageIdx));
      fillRingSlice(rawL, off, rawR, off, this.ringBuf);

      const zz = lively ? 0.9 + q * 17.0 : 1.05 + q * 7.5;
      const ox = lively ? 3.0 * Math.sin(q * 2.6 + p.timeSec * 0.33 * p.speed) * Math.pow(q, 1.4) : 0;
      const oy = lively ? 2.0 * Math.sin(q * 2.1 + p.timeSec * 0.27 * p.speed + 1) * Math.pow(q, 1.4) : 0;

      // Halványítás a két végen (nyugodtnál a messzi vég halvány fénypont)
      const depthFade = lively
        ? Math.pow(1 - q, 1.25) * 1.15
        : Math.min(1, q / 0.1) * Math.min(1, (1 - q) / 0.06) * (1 - 0.45 * q);

      const rowOff = k * RING_POINTS;
      for (let i = 0; i < RING_POINTS; i++) {
        const s = this.ringBuf[i]!;
        const rad = lively ? 2.15 - 1.15 * s * (1 - 0.25 * q) : 2.0 - 0.95 * s;
        const x0 = rad * RING_COS[i]! + ox;
        const y0 = rad * RING_SIN[i]! + oy;
        const x1 = x0 * cr - y0 * sr;
        const y1 = x0 * sr + y0 * cr;

        const idx = rowOff + i;
        this.gridX[idx] = x1;
        this.gridY[idx] = y1;
        this.gridZ[idx] = -zz; // A kamera origóban áll és -Z irányba néz

        const level = p.hdr ? (lively ? 0.13 + 1.25 * s : 0.12 + 1.1 * s) : (0.22 + 1.35 * s) * 1.65;
        const intensity = depthFade * level * density * p.calmGain * (p.hdr ? p.lineGain : 1);
        samplePaletteInto(p.palette, paletteInput(p.palette, s, RING_U[i]!), this.tmpRgb, 0, intensity, p.hdr);
        this.gridR[idx] = this.tmpRgb[0]!;
        this.gridG[idx] = this.tmpRgb[1]!;
        this.gridB[idx] = this.tmpRgb[2]!;
      }
    }

    let ptr = 0;
    // 1. Zárt gyűrűk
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
    // 2. Hosszanti szálak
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

        this.colArr[ptr] = this.gridR[a]! * 0.7;
        this.colArr[ptr + 1] = this.gridG[a]! * 0.7;
        this.colArr[ptr + 2] = this.gridB[a]! * 0.7;
        this.colArr[ptr + 3] = this.gridR[c]! * 0.7;
        this.colArr[ptr + 4] = this.gridG[c]! * 0.7;
        this.colArr[ptr + 5] = this.gridB[c]! * 0.7;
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
