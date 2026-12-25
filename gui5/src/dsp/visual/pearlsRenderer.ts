/**
 * 4 · Gyöngyök 3D rajzoló (látványterv gyongyok() átirata Three.js alá).
 * Csak a gyöngyök, cső nélkül: balról jobbra a hangmagasság, felfelé a hangerő, hátrafelé az idő.
 * A gyöngyök színe a választott színvilágból jön, a hangmagasság szerint.
 * Képkockánként nulla memóriafoglalás: előre foglalt InstancedMesh és LineSegments pufferek.
 */
import type { ThreeRuntime } from "@/dsp/threeLoader";
import { MAX_PEARLS, type Pearl } from "./noteDetector";
import { samplePaletteInto } from "./palettes";
import { PEARL_FREQS, PEARL_LEVELS, PEARL_TIMES, type ScaleLabel } from "./labels";
import type { VisualPaletteId, VisualView } from "./types";

const MAX_LINK_SEGS = MAX_PEARLS * 2;
const PEARL_LIFE_SEC = 14.0;

export interface PearlsDrawParams {
  pearls: readonly Pearl[];
  palette: VisualPaletteId;
  timeSec: number;
  speed: number;
  calmGain: number;
  view: VisualView;
  /** A frekvenciatengely hossza a térben */
  width: number;
  /** Összeadódó fény (VisualGlow) */
  hdr: boolean;
  lineGain: number;
}

const F_LO = 40;
const F_HI = 16000;
const FLOOR_Y = -1.45;
const Z_NEAR = -1.6;
const DB_RANGE = 24;

const freqU = (hz: number) => Math.max(0, Math.min(1, Math.log(hz / F_LO) / Math.log(F_HI / F_LO)));
/** A régebbi hangok egyre lassabban távolodnak, így a végtelen is belefér a képbe. */
const timeZ = (sec: number, speed: number) => Z_NEAR + 3.5 * (1 - Math.exp((-sec * Math.max(0.4, speed)) / 7.5));
const levelY = (strength: number) => (Math.pow(Math.max(0, strength), 0.8) - 0.45) * 2.7;

/** Egy skálafelirat helye a gyöngyök terében, a nézettel elfordítva. */
export function pearlLabelPoint(label: ScaleLabel, view: VisualView, width: number, speed: number, out: Float32Array): void {
  const x = label.axis === "freq" ? (freqU(label.value) - 0.5) * width : label.axis === "level" ? -width / 2 : width / 2;
  const y = label.axis === "level" ? levelY(1 + label.value / DB_RANGE) : FLOOR_Y;
  const z = label.axis === "time" ? timeZ(label.value, speed) : Z_NEAR;
  const z1 = -x * Math.sin(view.yaw) + z * Math.cos(view.yaw);
  out[0] = x * Math.cos(view.yaw) + z * Math.sin(view.yaw);
  out[1] = y * Math.cos(view.pitch) - z1 * Math.sin(view.pitch);
  out[2] = -(y * Math.sin(view.pitch) + z1 * Math.cos(view.pitch));
}

const GRID_LINES = PEARL_FREQS.length + PEARL_TIMES.length + PEARL_LEVELS.length + 2;

export class PearlsRenderer {
  readonly group: any;
  private readonly sphereGeo: any;
  private readonly sphereMat: any;
  private readonly mesh: any;
  private readonly linkGeo: any;
  private readonly linkMat: any;
  private readonly links: any;
  private readonly axisGeo: any;
  private readonly axisMat: any;
  private readonly axes: any;

  private readonly linkPos = new Float32Array(MAX_LINK_SEGS * 2 * 3);
  private readonly linkCol = new Float32Array(MAX_LINK_SEGS * 2 * 3);
  private readonly axisPos = new Float32Array(GRID_LINES * 2 * 3);
  private readonly axisCol = new Float32Array(GRID_LINES * 2 * 3);
  private readonly aliveOrder = new Int32Array(MAX_PEARLS);
  private readonly px = new Float32Array(MAX_PEARLS);
  private readonly py = new Float32Array(MAX_PEARLS);
  private readonly pz = new Float32Array(MAX_PEARLS);
  private readonly pr = new Float32Array(MAX_PEARLS);
  private readonly pg = new Float32Array(MAX_PEARLS);
  private readonly pb = new Float32Array(MAX_PEARLS);
  private readonly tmpRgb = new Float32Array(3);
  private readonly mat4: any;
  private readonly tmpColor: any;

  constructor(THREE: ThreeRuntime) {
    const T = THREE as any;
    const GroupCtor = T.Group ?? T.Object3D;
    this.group = new GroupCtor();
    this.mat4 = new THREE.Matrix4();
    this.tmpColor = new THREE.Color();

    // Számozott rács: a padlón a frekvencia és az idő, a bal falon a szint
    this.axisGeo = new THREE.BufferGeometry();
    this.axisGeo.setAttribute("position", new THREE.BufferAttribute(this.axisPos, 3));
    this.axisGeo.setAttribute("color", new THREE.BufferAttribute(this.axisCol, 3));
    this.axisMat = new THREE.LineBasicMaterial({ vertexColors: true, transparent: true, opacity: 0.45 });
    this.axes = new THREE.LineSegments(this.axisGeo, this.axisMat);
    this.axes.frustumCulled = false;
    this.group.add(this.axes);

    // Összekötő szálak (külön basszus, külön többi)
    this.linkGeo = new THREE.BufferGeometry();
    this.linkGeo.setAttribute("position", new THREE.BufferAttribute(this.linkPos, 3));
    this.linkGeo.setAttribute("color", new THREE.BufferAttribute(this.linkCol, 3));
    this.linkMat = new THREE.LineBasicMaterial({
      vertexColors: true,
      transparent: true,
      opacity: 0.85,
      depthWrite: false,
      blending: T.AdditiveBlending ?? 2,
    });
    this.links = new THREE.LineSegments(this.linkGeo, this.linkMat);
    this.links.frustumCulled = false;
    this.group.add(this.links);

    // Árnyalt 3D golyók (egyetlen draw call, InstancedMesh).
    // Az instanceColor-t az első renderelés előtt létre kell hozni, hogy a Three.js r128 shader bekapcsolja.
    this.sphereGeo = new T.SphereGeometry(1, 22, 16);
    const MatCtor = T.MeshPhongMaterial ?? T.MeshLambertMaterial ?? T.MeshBasicMaterial;
    this.sphereMat = new MatCtor({ color: 0xffffff, specular: 0x777777, shininess: 55 });
    this.mesh = new T.InstancedMesh(this.sphereGeo, this.sphereMat, MAX_PEARLS);
    this.tmpColor.setRGB(1, 1, 1);
    for (let i = 0; i < MAX_PEARLS; i++) this.mesh.setColorAt(i, this.tmpColor);
    if (this.mesh.instanceColor) this.mesh.instanceColor.needsUpdate = true;
    this.mesh.count = 0;
    this.mesh.frustumCulled = false;
    this.group.add(this.mesh);
  }

  update(p: PearlsDrawParams): void {
    const { yaw, pitch } = p.view;
    const half = p.width / 2;
    const cy = Math.cos(yaw);
    const sy = Math.sin(yaw);
    const cp = Math.cos(pitch);
    const sp = Math.sin(pitch);

    const rotX = (x: number, _y: number, z: number) => x * cy + z * sy;
    const rotY = (x: number, y: number, z: number) => {
      const z1 = -x * sy + z * cy;
      return y * cp - z1 * sp;
    };
    const rotZ = (x: number, y: number, z: number) => {
      const z1 = -x * sy + z * cy;
      return -(y * sp + z1 * cp);
    };

    // Tengelyek frissítése
    const axShade = p.hdr ? 0.09 * p.lineGain : 0.28;
    this.axisMat.opacity = p.hdr ? 1 : 0.45;
    let seg = 0;
    const line = (x0: number, y0: number, z0: number, x1: number, y1: number, z1: number, shade: number) => {
      const o = seg++ * 6;
      this.axisPos[o] = rotX(x0, y0, z0);
      this.axisPos[o + 1] = rotY(x0, y0, z0);
      this.axisPos[o + 2] = rotZ(x0, y0, z0);
      this.axisPos[o + 3] = rotX(x1, y1, z1);
      this.axisPos[o + 4] = rotY(x1, y1, z1);
      this.axisPos[o + 5] = rotZ(x1, y1, z1);
      for (let k = 0; k < 6; k++) this.axisCol[o + k] = shade;
    };
    const far = Z_NEAR + 3.5;
    for (const hz of PEARL_FREQS) {
      const x = (freqU(hz) - 0.5) * p.width;
      line(x, FLOOR_Y, Z_NEAR, x, FLOOR_Y, far, axShade * (hz === 100 || hz === 1000 || hz === 10000 ? 0.7 : 0.35));
    }
    for (const sec of PEARL_TIMES) {
      const z = timeZ(sec, p.speed);
      line(-half, FLOOR_Y, z, half, FLOOR_Y, z, axShade * (sec === 0 ? 1 : 0.4));
    }
    for (const db of PEARL_LEVELS) {
      const y = levelY(1 + db / DB_RANGE);
      line(-half, y, Z_NEAR, -half, y, far, axShade * 0.4);
    }
    line(-half, FLOOR_Y, Z_NEAR, -half, levelY(1), Z_NEAR, axShade);
    line(-half, FLOOR_Y, far, -half, levelY(1), far, axShade * 0.4);
    this.axisGeo.attributes.position.needsUpdate = true;
    this.axisGeo.attributes.color.needsUpdate = true;

    // Élő gyöngyök összegyűjtése és születési idő szerinti rendezése (in-place beszúró rendezés, 0 allokáció)
    let aliveN = 0;
    for (let i = 0; i < p.pearls.length && aliveN < MAX_PEARLS; i++) {
      const item = p.pearls[i]!;
      if (!item.alive) continue;
      const age = p.timeSec - item.bornSec;
      if (age < 0 || age > PEARL_LIFE_SEC) continue;
      this.aliveOrder[aliveN++] = i;
    }
    for (let i = 1; i < aliveN; i++) {
      const key = this.aliveOrder[i]!;
      const keyBorn = p.pearls[key]!.bornSec;
      let j = i - 1;
      while (j >= 0 && p.pearls[this.aliveOrder[j]!]!.bornSec > keyBorn) {
        this.aliveOrder[j + 1] = this.aliveOrder[j]!;
        j--;
      }
      this.aliveOrder[j + 1] = key;
    }

    const mArr = this.mat4.elements as Float32Array;

    for (let idx = 0; idx < aliveN; idx++) {
      const item = p.pearls[this.aliveOrder[idx]!]!;
      const age = Math.max(0, p.timeSec - item.bornSec);
      const x0 = (freqU(item.freqHz) - 0.5) * p.width;
      const y0 = levelY(item.strength);
      const z0 = timeZ(age, p.speed);

      const rx = rotX(x0, y0, z0);
      const ry = rotY(x0, y0, z0);
      const rz = rotZ(x0, y0, z0);
      this.px[idx] = rx;
      this.py[idx] = ry;
      this.pz[idx] = rz;

      const camDist = -rz + 7.0;
      const near = Math.max(0.22, Math.min(1, (10.2 - camDist) / 4.2));
      const ageFade = (0.45 + 0.55 * Math.exp(-age / 9)) * Math.min(1, (PEARL_LIFE_SEC - age) / 2.5);
      const flash = Math.exp(-age / 0.14);

      samplePaletteInto(p.palette, item.u, this.tmpRgb, 0, near * ageFade * p.calmGain * (p.hdr ? 1.35 : 1.18), p.hdr);
      const fMix = (p.hdr ? 0.85 : 0.65) * flash;
      const fAdd = (p.hdr ? 1.15 : 0.95) * flash;
      const cr = this.tmpRgb[0]! * (1 - fMix) + fAdd;
      const cg = this.tmpRgb[1]! * (1 - fMix) + fAdd;
      const cb = this.tmpRgb[2]! * (1 - fMix) + fAdd;
      this.pr[idx] = cr;
      this.pg[idx] = cg;
      this.pb[idx] = cb;

      const radius =
        (0.05 + 0.11 * Math.pow(item.strength, 1.5)) *
        (0.55 + 0.45 * Math.exp(-age / 3) + 0.75 * flash) *
        Math.sqrt(Math.max(0.15, ageFade));

      // Transzformációs mátrix (csak eltolás + egyenletes skála)
      mArr[0] = radius; mArr[1] = 0; mArr[2] = 0; mArr[3] = 0;
      mArr[4] = 0; mArr[5] = radius; mArr[6] = 0; mArr[7] = 0;
      mArr[8] = 0; mArr[9] = 0; mArr[10] = radius; mArr[11] = 0;
      mArr[12] = rx; mArr[13] = ry; mArr[14] = rz; mArr[15] = 1;
      this.mesh.setMatrixAt(idx, this.mat4);
      this.tmpColor.setRGB(cr, cg, cb);
      this.mesh.setColorAt(idx, this.tmpColor);
    }

    this.mesh.count = aliveN;
    if (this.mesh.instanceMatrix) this.mesh.instanceMatrix.needsUpdate = true;
    if (this.mesh.instanceColor) this.mesh.instanceColor.needsUpdate = true;

    this.linkMat.opacity = p.hdr ? 1 : 0.85;
    // Szálak: külön a basszus (< 170 Hz), külön a többi, ha < 0,75 mp az időkülönbség
    let lPtr = 0;
    for (const wantBass of [true, false]) {
      let prevIdx = -1;
      let prevBorn = 0;
      for (let idx = 0; idx < aliveN; idx++) {
        const item = p.pearls[this.aliveOrder[idx]!]!;
        if (item.isBass !== wantBass) continue;
        if (prevIdx >= 0 && item.bornSec - prevBorn < 0.75 && lPtr + 6 <= this.linkPos.length) {
          const age = Math.max(0, p.timeSec - item.bornSec);
          const boost = (0.3 + 1.4 * Math.exp(-age / 0.4)) * Math.exp(-age / 3.5) * (p.hdr ? p.lineGain : 1);
          this.linkPos[lPtr] = this.px[prevIdx]!;
          this.linkPos[lPtr + 1] = this.py[prevIdx]!;
          this.linkPos[lPtr + 2] = this.pz[prevIdx]!;
          this.linkPos[lPtr + 3] = this.px[idx]!;
          this.linkPos[lPtr + 4] = this.py[idx]!;
          this.linkPos[lPtr + 5] = this.pz[idx]!;

          this.linkCol[lPtr] = this.pr[prevIdx]! * boost;
          this.linkCol[lPtr + 1] = this.pg[prevIdx]! * boost;
          this.linkCol[lPtr + 2] = this.pb[prevIdx]! * boost;
          this.linkCol[lPtr + 3] = this.pr[idx]! * boost;
          this.linkCol[lPtr + 4] = this.pg[idx]! * boost;
          this.linkCol[lPtr + 5] = this.pb[idx]! * boost;
          lPtr += 6;
        }
        prevIdx = idx;
        prevBorn = item.bornSec;
      }
    }
    this.linkGeo.setDrawRange(0, lPtr / 3);
    this.linkGeo.attributes.position.needsUpdate = true;
    this.linkGeo.attributes.color.needsUpdate = true;
  }

  dispose(): void {
    this.sphereGeo.dispose?.();
    this.sphereMat.dispose?.();
    this.linkGeo.dispose?.();
    this.linkMat.dispose?.();
    this.axisGeo.dispose?.();
    this.axisMat.dispose?.();
  }
}
