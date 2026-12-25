/**
 * 5 · Gyöngycső 3D rajzoló (látványterv gyongycso() átirata Three.js alá).
 * Az Időcső (halványabban, nagyobb átmérővel), rajta minden megszólaló hang egy gyöngy:
 * felvillan, a csővel fordul, kifelé sodródik, és szál köti össze a következővel.
 * A gyöngyök színe is a választott színvilágból jön, a hangmagasság szerint.
 */
import type { ThreeRuntime } from "@/dsp/threeLoader";
import { MAX_PEARLS, type Pearl } from "./noteDetector";
import { samplePaletteInto } from "./palettes";
import type { VisualHistoryRing } from "./spectrumAdapter";
import { TUBE_NOW_ANGLE, tubeBase, tubeRadiusAt, TubeRenderer } from "./tubeRenderer";
import type { VisualPaletteId, VisualView } from "./types";

const MAX_LINK_SEGS = MAX_PEARLS * 2;

export interface PearlTubeDrawParams {
  history: VisualHistoryRing;
  pearls: readonly Pearl[];
  palette: VisualPaletteId;
  timeSec: number;
  turnSec: number;
  view: VisualView;
  diameter: number;
  length: number;
  calmGain: number;
  reducedMotion: boolean;
  /** Összeadódó fény (VisualGlow) */
  hdr: boolean;
  lineGain: number;
  phase?: number;
  stepsPerSec: number;
}

export class PearlTubeRenderer {
  readonly group: any;
  private readonly tube: TubeRenderer;
  private readonly sphereGeo: any;
  private readonly sphereMat: any;
  private readonly mesh: any;
  private readonly linkGeo: any;
  private readonly linkMat: any;
  private readonly links: any;

  private readonly linkPos = new Float32Array(MAX_LINK_SEGS * 2 * 3);
  private readonly linkCol = new Float32Array(MAX_LINK_SEGS * 2 * 3);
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

    this.tube = new TubeRenderer(THREE);
    this.group.add(this.tube.group);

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

  update(p: PearlTubeDrawParams): void {
    // 1. Halványabb Időcső alap
    const delay = this.tube.delaySec(p.stepsPerSec);
    this.tube.update({
      history: p.history,
      // A szivárvány a gyöngyöké; alattuk a cső nyugodt, hangerő szerinti színt kap
      palette: p.palette === "szivarvany" ? "viz" : p.palette,
      turnSec: p.turnSec,
      view: p.view,
      diameter: p.diameter,
      length: p.length,
      lineGain: p.lineGain,
      phase: p.phase,
      dimFactor: 0.42,
      calmGain: p.calmGain,
      hdr: p.hdr,
      stepsPerSec: p.stepsPerSec,
    });

    // 2. Gyöngyök a csővel együtt forogva és kifelé sodródva
    const { yaw, pitch } = p.view;
    // Egy fordulatnál tovább nem marad gyöngy, így sűrű zenénél sem rakódnak egymásra
    const life = Math.min(18, p.turnSec * 0.93);
    const reach = tubeBase(p.diameter) + 1.6;
    const cy = Math.cos(yaw);
    const sy = Math.sin(yaw);
    const cp = Math.cos(pitch);
    const sp = Math.sin(pitch);

    let aliveN = 0;
    for (let i = 0; i < p.pearls.length && aliveN < MAX_PEARLS; i++) {
      const item = p.pearls[i]!;
      if (!item.alive) continue;
      const age = p.timeSec - item.bornSec;
      if (age < 0 || age > life) continue;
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
      const r =
        tubeRadiusAt(item.u, item.tubeLevel, p.diameter) +
        0.05 +
        (p.reducedMotion ? 0 : 0.05 * Math.pow(age, 0.85));
      const th = p.reducedMotion
        ? TUBE_NOW_ANGLE
        : TUBE_NOW_ANGLE - (Math.max(0, age - delay) / Math.max(4, p.turnSec)) * 2 * Math.PI * 0.965;

      const x0 = (item.u - 0.5) * p.length;
      const y0 = r * Math.sin(th);
      const z0 = -r * Math.cos(th);

      const x1 = x0 * cy + z0 * sy;
      const z1 = -x0 * sy + z0 * cy;
      const y2 = y0 * cp - z1 * sp;
      const z2 = y0 * sp + z1 * cp;

      this.px[idx] = x1;
      this.py[idx] = y2;
      this.pz[idx] = -z2;

      const camDist = z2 + 7.2;
      const near = Math.max(0.18, Math.min(1, (7.2 + 1.3 * reach - camDist) / (1.95 * reach)));
      const lifeFade = Math.max(0, Math.min(1, (life - age) / 3.5));
      const flash = Math.exp(-age / 0.13);

      samplePaletteInto(p.palette, item.u, this.tmpRgb, 0, near * lifeFade * p.calmGain * (p.hdr ? 1.35 : 1.2), p.hdr);
      const fMix = (p.hdr ? 0.85 : 0.65) * flash;
      const fAdd = (p.hdr ? 1.15 : 0.95) * flash;
      const cr = this.tmpRgb[0]! * (1 - fMix) + fAdd;
      const cg = this.tmpRgb[1]! * (1 - fMix) + fAdd;
      const cb = this.tmpRgb[2]! * (1 - fMix) + fAdd;
      this.pr[idx] = cr;
      this.pg[idx] = cg;
      this.pb[idx] = cb;

      const radius =
        (0.045 + 0.1 * Math.pow(item.strength, 1.4)) *
        (0.55 + 0.45 * Math.exp(-age / 2.5) + 0.75 * flash) *
        Math.sqrt(Math.max(0.15, lifeFade));

      mArr[0] = radius; mArr[1] = 0; mArr[2] = 0; mArr[3] = 0;
      mArr[4] = 0; mArr[5] = radius; mArr[6] = 0; mArr[7] = 0;
      mArr[8] = 0; mArr[9] = 0; mArr[10] = radius; mArr[11] = 0;
      mArr[12] = x1; mArr[13] = y2; mArr[14] = -z2; mArr[15] = 1;
      this.mesh.setMatrixAt(idx, this.mat4);
      this.tmpColor.setRGB(cr, cg, cb);
      this.mesh.setColorAt(idx, this.tmpColor);
    }

    this.mesh.count = aliveN;
    if (this.mesh.instanceMatrix) this.mesh.instanceMatrix.needsUpdate = true;
    if (this.mesh.instanceColor) this.mesh.instanceColor.needsUpdate = true;

    this.linkMat.opacity = p.hdr ? 1 : 0.85;
    // Összekötő szálak
    let lPtr = 0;
    for (const wantBass of [true, false]) {
      let prevIdx = -1;
      let prevBorn = 0;
      for (let idx = 0; idx < aliveN; idx++) {
        const item = p.pearls[this.aliveOrder[idx]!]!;
        if (item.isBass !== wantBass) continue;
        if (prevIdx >= 0 && item.bornSec - prevBorn < 0.75 && lPtr + 6 <= this.linkPos.length) {
          const age = Math.max(0, p.timeSec - item.bornSec);
          const boost = (0.4 + 1.3 * Math.exp(-age / 0.35)) * Math.exp(-age / 3) * (p.hdr ? p.lineGain : 1);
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
    this.tube.dispose();
    this.sphereGeo.dispose?.();
    this.sphereMat.dispose?.();
    this.linkGeo.dispose?.();
    this.linkMat.dispose?.();
  }
}
