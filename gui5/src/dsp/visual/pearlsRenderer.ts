/**
 * 4 · Gyöngyök 3D rajzoló (látványterv gyongyok() átirata Three.js alá).
 * Csak a gyöngyök, cső nélkül: balról jobbra a hangmagasság, felfelé a hangerő, hátrafelé az idő.
 * A gyöngyök színe a választott színvilágból jön, a hangmagasság szerint.
 * Képkockánként nulla memóriafoglalás: előre foglalt InstancedMesh és LineSegments pufferek.
 */
import type { ThreeRuntime } from "@/dsp/threeLoader";
import { MAX_PEARLS, type Pearl } from "./noteDetector";
import { samplePaletteInto } from "./palettes";
import type { VisualPaletteId } from "./types";

const MAX_LINK_SEGS = MAX_PEARLS * 2;
const PEARL_LIFE_SEC = 14.0;

export interface PearlsDrawParams {
  pearls: readonly Pearl[];
  palette: VisualPaletteId;
  timeSec: number;
  speed: number;
  calmGain: number;
  reducedMotion: boolean;
  /** Összeadódó fény (VisualGlow) */
  hdr: boolean;
}

/** A gyöngyfelhő állása: lassan ide-oda fordul, a tengelyek feliratai így mindig olvashatók. */
export function pearlsAngles(timeSec: number, speed: number, reducedMotion: boolean): { yaw: number; pitch: number } {
  if (reducedMotion) return { yaw: -0.42, pitch: -0.3 };
  return {
    yaw: 0.35 - 0.8 * Math.cos(timeSec * 0.14 * speed),
    pitch: -0.3 + 0.05 * Math.sin(timeSec * 0.4 * speed),
  };
}

/** A három tengely feliratának helye: mély, magas, hangos, régebbi. */
export const PEARL_LABELS = [
  { key: "vis.axis.low", x: -2.2, y: -1.5, z: -1.7 },
  { key: "vis.axis.high", x: 2.6, y: -1.5, z: -1.7 },
  { key: "vis.axis.loud", x: -2.6, y: 1.85, z: -1.7 },
  { key: "vis.axis.older", x: -2.6, y: -1.5, z: 1.95 },
] as const;

export function pearlLabelPoint(
  label: { x: number; y: number; z: number },
  timeSec: number,
  speed: number,
  reducedMotion: boolean,
  out: Float32Array
): void {
  const { yaw, pitch } = pearlsAngles(timeSec, speed, reducedMotion);
  const z1 = -label.x * Math.sin(yaw) + label.z * Math.cos(yaw);
  out[0] = label.x * Math.cos(yaw) + label.z * Math.sin(yaw);
  out[1] = label.y * Math.cos(pitch) - z1 * Math.sin(pitch);
  out[2] = -(label.y * Math.sin(pitch) + z1 * Math.cos(pitch));
}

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
  private readonly axisPos = new Float32Array(3 * 2 * 3);
  private readonly axisCol = new Float32Array(3 * 2 * 3);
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

    // 3 halvány tengelyvonal (mély-magas, hangos, régebbi)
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
    this.sphereGeo = new T.SphereGeometry(1, 14, 10);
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
    const { yaw, pitch } = pearlsAngles(p.timeSec, p.speed, p.reducedMotion);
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
    const axShade = p.hdr ? 0.09 : 0.28;
    this.axisMat.opacity = p.hdr ? 1 : 0.45;
    const axSegs: readonly [number, number, number, number, number, number][] = [
      [-2.6, -1.45, -1.7, 2.6, -1.45, -1.7],
      [-2.6, -1.45, -1.7, -2.6, 1.5, -1.7],
      [-2.6, -1.45, -1.7, -2.6, -1.45, 1.8],
    ];
    for (let i = 0; i < 3; i++) {
      const s = axSegs[i]!;
      const o = i * 6;
      this.axisPos[o] = rotX(s[0], s[1], s[2]);
      this.axisPos[o + 1] = rotY(s[0], s[1], s[2]);
      this.axisPos[o + 2] = rotZ(s[0], s[1], s[2]);
      this.axisPos[o + 3] = rotX(s[3], s[4], s[5]);
      this.axisPos[o + 4] = rotY(s[3], s[4], s[5]);
      this.axisPos[o + 5] = rotZ(s[3], s[4], s[5]);
      for (let k = 0; k < 6; k++) this.axisCol[o + k] = axShade;
    }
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
      const uu = Math.max(0, Math.min(1, Math.log(Math.max(42, item.freqHz) / 42) / Math.log(3400 / 42)));
      const x0 = (uu - 0.5) * 4.6;
      const y0 = (Math.pow(item.strength, 0.8) - 0.45) * 2.7;
      const z0 = -1.6 + 3.5 * (1 - Math.exp(-age / (7.5 / Math.max(0.4, p.speed))));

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
      const fAdd = (p.hdr ? 1.7 : 0.95) * flash;
      const cr = this.tmpRgb[0]! * (1 - fMix) + fAdd;
      const cg = this.tmpRgb[1]! * (1 - fMix) + fAdd;
      const cb = this.tmpRgb[2]! * (1 - fMix) + fAdd;
      this.pr[idx] = cr;
      this.pg[idx] = cg;
      this.pb[idx] = cb;

      const radius =
        (0.055 + 0.16 * Math.pow(item.strength, 1.5)) *
        (0.55 + 0.45 * Math.exp(-age / 3) + 1.35 * flash) *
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
          const boost = 0.26 + 1.4 * Math.exp(-age / 0.4);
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
