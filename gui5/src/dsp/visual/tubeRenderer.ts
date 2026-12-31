/**
 * 1 · Időcső 3D rajzoló (látványterv idocso() átirata Three.js alá).
 * Hosszában a frekvencia, körben az elmúlt másodpercek. A cső tömör: a hátsó oldal vonalai nem látszanak át rajta,
 * mert az egymásra eső két rács forgás közben kockásan villódzna.
 * Képkockánként nulla memóriafoglalás: előre foglalt BufferAttribute pufferek.
 */
import type { ThreeRuntime } from "@/dsp/threeLoader";
import { paletteInput, samplePaletteInto } from "./palettes";
import { VIS_BINS, VIS_F_MAX, VIS_F_MIN, type VisualHistoryRing } from "./spectrumAdapter";
import type { VisualPaletteId, VisualView } from "./types";

const MAX_RINGS = 166;
/** A mostani pillanat helye a cső kerületén: elöl, kicsivel a teteje alatt, hogy a cső ne takarja el */
export const TUBE_NOW_ANGLE = Math.PI * 0.44;
const RIB_STEP = 4;
/** Minden hányadik gyűrű kap vonalat. Sűrűbb, mozgó vonalsor a képfrissítéssel összeakadva ugrálni látszana. */
const LINE_EVERY_SURFACE = 6;
const LINE_EVERY_WIRE = 3;
// A felület fénye bal felülről, elölről jön (egységvektor), és a hozzá tartozó csillanás iránya
const LIGHT = [-0.36, 0.72, 0.593] as const;
const HALF = [-0.202, 0.403, 0.893] as const;
const RIB_COUNT = Math.ceil(VIS_BINS / RIB_STEP);
// Szegmensszámok: gyűrűnként (VIS_BINS - 1) + hosszanti szálak (MAX_RINGS - 1) * RIB_COUNT
const MAX_SEGMENTS = MAX_RINGS * (VIS_BINS - 1) + (MAX_RINGS - 1) * RIB_COUNT;

/** Csak a ténylegesen használt elemek töltődnek fel a videokártyára, nem az egész előre foglalt puffer. */
function uploadRange(attribute: any, count: number): void {
  if (attribute.updateRange) attribute.updateRange.count = count;
  attribute.needsUpdate = true;
}

export interface TubeDrawParams {
  history: VisualHistoryRing;
  palette: VisualPaletteId;
  turnSec: number;
  view: VisualView;
  /** Átmérő (1 = alap) és hossz a térben */
  diameter: number;
  length: number;
  /** Fényerő-szorzó (Időcső: 1.0, Gyöngycső alapjaként: 0.42) */
  dimFactor: number;
  /** Globális villogásgátolt fényerő (CalmBrightnessLimiter) */
  calmGain: number;
  /** Összeadódó fény (VisualGlow) */
  hdr: boolean;
  lineGain: number;
  /** A legutóbbi szelet óta eltelt idő, szeletekben (0..1): egyenletes mozgás */
  phase?: number;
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

/** A cső magja: ennyit nő az átmérő-beállítással; a hang kitérése erre rakódik rá. */
export function tubeBase(diameter: number): number {
  return Math.max(0.05, 0.26 + (diameter - 1) * 1.0);
}

/** A cső sugara adott normalizált frekvencián és spektrumszinten (a Gyöngycső is használja). */
export function tubeRadiusAt(u: number, level: number, diameter: number): number {
  const edge = Math.min(1, Math.min(u / 0.1, (1 - u) / 0.16));
  const taper = Math.pow(Math.max(0, edge), 0.7);
  return 0.1 + (tubeBase(diameter) + 1.22 * level) * taper;
}

/** A cső alatti frekvenciafelirat helye, a csővel együtt fordulva. */
export function tubeLabelPoint(hz: number, view: VisualView, diameter: number, length: number, out: Float32Array): void {
  const x0 = (Math.log(hz / VIS_F_MIN) / Math.log(VIS_F_MAX / VIS_F_MIN) - 0.5) * length;
  const y0 = -(tubeBase(diameter) + 1.5);
  const z1 = -x0 * Math.sin(view.yaw);
  out[0] = x0 * Math.cos(view.yaw);
  out[1] = y0 * Math.cos(view.pitch) - z1 * Math.sin(view.pitch);
  out[2] = -(y0 * Math.sin(view.pitch) + z1 * Math.cos(view.pitch));
}

/** Hány időszelet adjon egy gyűrűt; a határok közelében a régi marad, hogy a rajz ne épüljön újra feleslegesen. */
export function stepsPerRing(turnSec: number, prev = 0): number {
  const want = turnSec <= 10 ? 2 : turnSec <= 15 ? 3 : 4;
  if (prev === 2 && turnSec < 10.6) return 2;
  if (prev === 3 && turnSec > 9.4 && turnSec < 15.6) return 3;
  if (prev === 4 && turnSec > 14.4) return 4;
  return want;
}

/** Ennyi szelettel a hang után bújik elő a cső éle: addigra a domb kész, és többé nem változik. */
export function tubeDelaySteps(perRing: number): number {
  return perRing + (perRing - 1) / 2;
}

export class TubeRenderer {
  readonly group: any;
  private readonly geometry: any;
  private readonly material: any;
  private readonly lines: any;
  /** A cső tömör felülete. Az Időcsőnél színes és árnyékolt; a Gyöngycsőnél nem látszik, csak eltakarja, ami mögötte van. */
  private readonly body: any;
  private readonly bodyGeometry: any;
  private readonly bodyMaterial: any;
  private readonly bodyPos: Float32Array;
  private readonly bodyCol: Float32Array;
  private readonly bodyIndex: Uint32Array;
  private bodyRings = 0;
  private readonly posArr: Float32Array;
  private readonly colArr: Float32Array;
  private readonly gridX: Float32Array;
  private readonly gridY: Float32Array;
  private readonly gridZ: Float32Array;
  private readonly gridR: Float32Array;
  private readonly gridG: Float32Array;
  private readonly gridB: Float32Array;
  private readonly tmpRgb = new Float32Array(3);
  // A már megrajzolt gyűrűk: mindegyik egyszer készül el, utána csak fordul. (Ha minden képnél újra kiolvasnánk őket,
  // a két gyűrű közé eső hangok hol látszanának, hol nem, és a kész dombok villognának.)
  private readonly ringData = new Float32Array(MAX_RINGS * VIS_BINS);
  private readonly ringTag = new Float64Array(MAX_RINGS).fill(-1);
  private perRing = 0;
  private readonly edge = new Float32Array(VIS_BINS);

  constructor(THREE: ThreeRuntime, private readonly surface = false) {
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

    this.bodyPos = new Float32Array(MAX_RINGS * VIS_BINS * 3);
    this.bodyCol = new Float32Array(MAX_RINGS * VIS_BINS * 3);
    this.bodyIndex = new Uint32Array(MAX_RINGS * (VIS_BINS - 1) * 6);
    this.bodyGeometry = new THREE.BufferGeometry();
    this.bodyGeometry.setAttribute("position", new THREE.BufferAttribute(this.bodyPos, 3));
    this.bodyGeometry.setAttribute("color", new THREE.BufferAttribute(this.bodyCol, 3));
    this.bodyGeometry.setIndex(new THREE.BufferAttribute(this.bodyIndex, 1));
    this.bodyMaterial = new (THREE as any).MeshBasicMaterial({
      colorWrite: surface,
      vertexColors: surface,
      side: (THREE as any).DoubleSide ?? 2,
      // Egy hajszállal a vonalak mögött, hogy a saját oldalának rácsát ne takarja el
      polygonOffset: true,
      polygonOffsetFactor: 1.5,
      polygonOffsetUnits: 4,
    });
    this.body = new (THREE as any).Mesh(this.bodyGeometry, this.bodyMaterial);
    this.body.frustumCulled = false;

    const GroupCtor = (THREE as any).Group ?? (THREE as any).Object3D;
    this.group = GroupCtor ? new GroupCtor() : this.lines;
    if (this.group !== this.lines) {
      this.group.add(this.body);
      this.group.add(this.lines);
    }
  }

  /** A felület háromszögei; az utolsó szelet után az elsőhöz zárul, hogy a résen se lehessen belátni. */
  private buildBody(rings: number): void {
    if (rings === this.bodyRings) return;
    this.bodyRings = rings;
    let k = 0;
    for (let m = 0; m < rings; m++) {
      const r0 = m * VIS_BINS;
      const r1 = ((m + 1) % rings) * VIS_BINS;
      for (let b = 0; b < VIS_BINS - 1; b++) {
        this.bodyIndex[k++] = r0 + b;
        this.bodyIndex[k++] = r1 + b;
        this.bodyIndex[k++] = r0 + b + 1;
        this.bodyIndex[k++] = r1 + b;
        this.bodyIndex[k++] = r1 + b + 1;
        this.bodyIndex[k++] = r0 + b + 1;
      }
    }
    this.bodyGeometry.index.needsUpdate = true;
    this.bodyGeometry.setDrawRange(0, k);
  }

  /** A felület színezése: fény és árnyék a domborzat meredeksége szerint, a legrégebbi rész felé halványulva. */
  private shadeBody(rings: number): void {
    const { gridX: X, gridY: Y, gridZ: Z, bodyCol } = this;
    for (let m = 0; m < rings; m++) {
      const up = Math.max(0, m - 1) * VIS_BINS;
      const dn = Math.min(rings - 1, Math.max(2, m + 1)) * VIS_BINS;
      const row = m * VIS_BINS;
      const age = 1 - 0.4 * (m / rings);
      for (let b = 0; b < VIS_BINS; b++) {
        const l = row + Math.max(0, b - 1);
        const r = row + Math.min(VIS_BINS - 1, b + 1);
        const ax = X[r]! - X[l]!, ay = Y[r]! - Y[l]!, az = Z[r]! - Z[l]!;
        const bx = X[dn + b]! - X[up + b]!, by = Y[dn + b]! - Y[up + b]!, bz = Z[dn + b]! - Z[up + b]!;
        let nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx;
        // A körüljárás iránya állandó, ezért a kifelé mutató normális előjele is az
        const k = -1 / Math.max(1e-9, Math.sqrt(nx * nx + ny * ny + nz * nz));
        nx *= k;
        ny *= k;
        nz *= k;
        const diffuse = Math.max(0, nx * LIGHT[0] + ny * LIGHT[1] + nz * LIGHT[2]);
        const spec = Math.pow(Math.max(0, nx * HALF[0] + ny * HALF[1] + nz * HALF[2]), 28) * 0.16;
        const light = (0.24 + 1.05 * diffuse) * age;
        const i = (row + b) * 3;
        const lum = spec * (bodyCol[i]! + bodyCol[i + 1]! + bodyCol[i + 2]!);
        bodyCol[i] = bodyCol[i]! * light + lum;
        bodyCol[i + 1] = bodyCol[i + 1]! * light + lum;
        bodyCol[i + 2] = bodyCol[i + 2]! * light + lum;
      }
    }
    uploadRange(this.bodyGeometry.attributes.color, rings * VIS_BINS * 3);
  }

  /** A `group`. gyűrű adatainak helye; az első kéréskor számolja ki a hozzá tartozó szeletekből. */
  private ringRow(history: VisualHistoryRing, group: number): number {
    const slot = group % MAX_RINGS;
    const row = slot * VIS_BINS;
    if (this.ringTag[slot] === group) return row;
    this.ringTag[slot] = group;
    const raw = history.rawMono();
    const newest = history.total() - 1;
    for (let b = 0; b < VIS_BINS; b++) {
      let max = 0;
      let sum = 0;
      for (let k = 0; k < this.perRing; k++) {
        const off = history.sliceOffset(newest - (group * this.perRing + k));
        const s = off < 0 ? 0 : raw[off + b]!;
        if (s > max) max = s;
        sum += s;
      }
      // Félig a csúcs, félig az átlag: a rövid ütés sem vész el, és a hosszú hang sem ugrál
      this.ringData[row + b] = 0.5 * max + (0.5 * sum) / this.perRing;
    }
    return row;
  }

  /** A késés másodpercben (a gyöngyök ugyanennyivel indulnak el a cső élétől) */
  delaySec(stepsPerSec: number): number {
    return tubeDelaySteps(this.perRing || 3) / stepsPerSec;
  }

  update(p: TubeDrawParams): void {
    const totalSteps = p.turnSec * p.stepsPerSec;
    const per = stepsPerRing(p.turnSec, this.perRing);
    if (per !== this.perRing) {
      this.perRing = per;
      this.ringTag.fill(-1);
    }
    const phase = p.phase ?? 0;
    const total = p.history.total();
    // Az utolsó kész gyűrű sorszáma, és hogy a közepe hány szelettel ezelőtti
    const lastGroup = Math.floor(total / per) - 1;
    const lastAge = total - 1 - (lastGroup * per + (per - 1) / 2) + phase;
    // Az él két kész gyűrű közötti pont: a legújabb gyűrű folyamatosan, végleges alakban bújik elő mögüle
    const delay = tubeDelaySteps(per);
    const w = Math.max(0, Math.min(1, (delay - lastAge) / per));
    const e0 = lastGroup < 0 ? -1 : this.ringRow(p.history, lastGroup);
    const e1 = lastGroup < 1 ? -1 : this.ringRow(p.history, lastGroup - 1);
    for (let b = 0; b < VIS_BINS; b++) {
      this.edge[b] = (e0 < 0 ? 0 : this.ringData[e0 + b]! * (1 - w)) + (e1 < 0 ? 0 : this.ringData[e1 + b]! * w);
    }
    const rings = Math.max(8, Math.min(MAX_RINGS - 2, 1 + Math.ceil((totalSteps + delay - lastAge) / per)));
    const { yaw, pitch } = p.view;
    const base = tubeBase(p.diameter);
    // A közeli és a távoli oldal fénye a cső vastagságához igazodik
    const reach = base + 1.3;
    const lineGain = p.hdr ? p.lineGain : 1;
    const cy = Math.cos(yaw);
    const sy = Math.sin(yaw);
    const cp = Math.cos(pitch);
    const sp = Math.sin(pitch);

    const baseGain = p.dimFactor * p.calmGain * (p.hdr ? lineGain : 1.55);
    this.material.opacity = p.hdr ? 1 : 0.92;

    for (let m = 0; m < rings; m++) {
      // A 0. gyűrű a cső éle; a többi kész, és a korával együtt fordul el
      const group = lastGroup - m;
      const t = m === 0 ? 0 : Math.min(1, (lastAge + m * per - delay) / totalSteps);
      const src = m === 0 ? this.edge : this.ringData;
      // A legrégebbi rész a cső hátulján lágyan elsimul, így a varratnál semmi sem tűnik el ugrással
      const tail = Math.max(0, Math.min(1, (1 - t) / 0.16));
      const srcOff = m === 0 ? 0 : group < 0 ? -1 : this.ringRow(p.history, group);
      const th = TUBE_NOW_ANGLE - t * 2 * Math.PI * 0.965;
      const sinTh = Math.sin(th);
      const cosTh = Math.cos(th);
      const ageFade = 1 - 0.62 * t;
      const rowOff = m * VIS_BINS;

      for (let b = 0; b < VIS_BINS; b++) {
        const s = srcOff < 0 ? 0 : src[srcOff + b]! * tail;
        const u = b / (VIS_BINS - 1);
        const r = 0.1 + (base + 1.22 * s) * TUBE_END_TAPER[b]!;
        const px0 = (u - 0.5) * p.length;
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
        this.bodyPos[idx * 3] = x1;
        this.bodyPos[idx * 3 + 1] = y2;
        this.bodyPos[idx * 3 + 2] = -z2;

        // Mélységi közelítés + szín
        const camDist = z2 + 7.2;
        const near = p.hdr
          ? Math.pow(Math.max(0.1, Math.min(1, (7.2 + 0.9 * reach - camDist) / (1.73 * reach))), 1.6)
          : Math.pow(Math.max(0.18, Math.min(1, (7.2 + reach - camDist) / (1.73 * reach))), 1.35);
        const intensity = near * ageFade * (p.hdr ? 0.26 + 1.25 * s : 0.34 + 1.35 * s) * baseGain;
        samplePaletteInto(p.palette, paletteInput(p.palette, s, u), this.tmpRgb, 0, intensity, p.hdr);
        if (this.surface) {
          samplePaletteInto(p.palette, paletteInput(p.palette, s, u), this.bodyCol, idx * 3, p.calmGain * (p.hdr ? 0.14 + 0.62 * s : 0.42 + 0.58 * s), p.hdr);
          // A rács itt csak finom rajzolat a felületen
          for (let k = 0; k < 3; k++) this.tmpRgb[k] = this.tmpRgb[k]! * 0.42;
        }
        let cr = this.tmpRgb[0]!;
        let cg = this.tmpRgb[1]!;
        let cb = this.tmpRgb[2]!;
        if (m === 0 && p.hdr) {
          const now = 0.55 * (0.25 + s) * p.calmGain * lineGain;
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

    this.buildBody(rings);
    if (this.surface) this.shadeBody(rings);
    uploadRange(this.bodyGeometry.attributes.position, rings * VIS_BINS * 3);

    // Szegmensek másolása az előre foglalt pufferbe
    let ptr = 0;
    // 1. Gyűrűk (frekvencia mentén)
    const every = this.surface ? LINE_EVERY_SURFACE : LINE_EVERY_WIRE;
    for (let m = 0; m < rings; m++) {
      if (m > 0 && (lastGroup - m) % every !== 0) continue;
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
    uploadRange(this.geometry.attributes.position, ptr);
    uploadRange(this.geometry.attributes.color, ptr);
  }

  dispose(): void {
    this.geometry.dispose?.();
    this.material.dispose?.();
    this.bodyGeometry.dispose?.();
    this.bodyMaterial.dispose?.();
  }
}
