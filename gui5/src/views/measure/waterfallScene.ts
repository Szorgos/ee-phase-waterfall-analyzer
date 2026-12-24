// A mért vízesés 3D rajza a becsomagolt three.js-szel (r128). A számítás (`dsp/waterfall3d.ts`) kész adatot ad; itt csak a
// geometria feltöltése és az árnyalók vannak. Rajz csak a `render` hívására készül, önálló ciklus nincs.
//
// - A felület a padlónál pontosan el van metszve (új csúcsokkal, `clipAtFloor`): a hang vége valódi körvonal, amit a videokártya
//   élsimítása simít, és az árnyalónak nem kell képpontokat eldobnia.
// - A felület elölről hátrafelé rajzolódik (a néző mindig elöl áll), így a takart képpontok árnyalása kimarad.
// - Az élek képpontban mért vastagságú, élsimított szalagok, kicsit a néző felé tolva: nem szaggatnak a saját felületükön.
// - A szín árnyalóban készül: a skála, a téma, a változat és a kurzor váltása nem tölt fel új geometriát.

import type { ThreeRuntime } from "@/dsp/threeLoader";
import {
  BOX_D,
  BOX_W,
  FOV,
  freqMarks,
  freqU,
  heightAt,
  labelsOnRight,
  levelAlphas,
  levelMarks,
  lineLevel,
  ridgeEnd,
  slicePitch,
  timeMarks,
  timeU,
  type Placed,
  type WaterfallModel,
  type WaterfallRidge,
} from "@/dsp/waterfall3d";

export const WATERFALL_STYLES = ["curtains", "surface", "lines"] as const;
/** „curtains”: felület a szeletek élével (alap); „surface”: lágy, megvilágított felület; „lines”: csak az élek. */
export type WaterfallStyle = (typeof WATERFALL_STYLES)[number];

/** Minden szín hatjegyű hex alakban. */
export interface WaterfallLook {
  style: WaterfallStyle;
  colorBy: "time" | "level";
  /** A szint skálája a halktól a hangosig, és az időé a háttérhez közelitől a tőle legtávolabbiig. */
  lut: readonly string[];
  timeLut: readonly string[];
  bg: string;
  ink: string;
  grid: string;
  gridStrong: string;
  accent: string;
  /** Az élek árnyéka és fénye: sötét, illetve világos felületen; soha nem fekete. */
  edgeDark: string;
  edgeLight: string;
}

/** A szeletek közti legkisebb távolság (képpont), amíg minden szelet éle látszik. */
export const LINE_MIN_PX: Readonly<Record<WaterfallStyle, number>> = { curtains: 2.2, surface: 2.2, lines: 2.4 };
/** Ennyivel van közelebb a nézőhöz egy él a saját felületénél (a tér egységében). */
const LINE_BIAS = 0.035;
/** A kurzor gerincének fél szélessége (a teljes szélesség arányában). */
const CURSOR_HALF_U = 0.011;

const COLOR_GLSL = `
uniform sampler2D uLut;
uniform vec3 uBg;
uniform float uByLevel;
uniform float uCursor;
uniform float uCursorHalf;
vec3 levelColor(float q) { return texture2D(uLut, vec2(clamp(q, 0.002, 0.998), 0.25)).rgb; }
vec3 timeColor(float q) { return texture2D(uLut, vec2(clamp(q, 0.002, 0.998), 0.75)).rgb; }
float rampT(float t) { return pow(clamp(t, 0.0, 1.0), 1.25); }
float aside(float u) { return uCursor < 0.0 ? 0.0 : smoothstep(uCursorHalf, uCursorHalf * 1.7, abs(u - uCursor)); }
`;

const BODY_VERT = `
attribute vec2 aGrad;
attribute vec2 aWall;
attribute float aT;
attribute float aTop;
uniform float uH;
varying float vY;
varying float vT;
varying float vTop;
varying float vU;
varying vec3 vN;
varying vec3 vP;
void main() {
  vY = position.y;
  vT = aT;
  vTop = aTop;
  vU = position.x / ${BOX_W.toFixed(1)};
  vN = dot(aWall, aWall) > 0.0 ? vec3(aWall.x, 0.0, aWall.y) : normalize(vec3(-aGrad.x * uH, 1.0, -aGrad.y * uH));
  vec3 p = vec3(position.x, position.y * uH, position.z);
  vP = p;
  gl_Position = projectionMatrix * (viewMatrix * vec4(p, 1.0));
}`;

const BODY_FRAG = `
precision highp float;
uniform float uStyle;
uniform vec3 uEdgeLight;
varying float vY;
varying float vT;
varying float vTop;
varying float vU;
varying vec3 vN;
varying vec3 vP;
${COLOR_GLSL}
void main() {
  vec3 col;
  if (uStyle > 1.5) col = uBg;
  else {
    if (uByLevel > 0.5) col = mix(levelColor(0.3 + 0.54 * clamp(vY, 0.0, 1.0)), uBg, 0.3 * (1.0 - vT));
    else {
      float lo = uStyle > 0.5 ? 0.08 : 0.1;
      float hi = uStyle > 0.5 ? 0.78 : 0.8;
      col = timeColor(mix(lo, hi, rampT(vT)) + 0.035 * (2.0 * vTop - 1.0));
    }
    if (uStyle > 0.5) {
      vec3 n = normalize(vN);
      vec3 l = normalize(vec3(-0.4, 0.75, 0.55));
      vec3 v = normalize(cameraPosition - vP);
      float diff = max(0.0, dot(n, l));
      float spec = pow(max(0.0, dot(n, normalize(l + v))), 24.0);
      col = min(col * (0.8 + 0.32 * diff), vec3(1.0));
      col = mix(col, uEdgeLight, 0.16 * spec);
    }
    col = mix(col, uBg, 0.62 * aside(vU));
  }
  gl_FragColor = vec4(col, 1.0);
}`;

const LINE_VERT = `
attribute vec3 aPrev;
attribute vec3 aNext;
attribute float aSide;
attribute float aT;
attribute float aLevel;
uniform float uH;
uniform vec2 uRes;
uniform vec2 uWidth;
uniform float uBias;
uniform vec4 uLevels;
varying float vD;
varying float vHalf;
varying float vY;
varying float vT;
varying float vU;
varying float vShow;
vec4 clip(vec3 p) { return projectionMatrix * (viewMatrix * vec4(p.x, p.y * uH, p.z, 1.0)); }
vec2 px(vec4 c) { return c.xy / max(c.w, 0.01) * uRes * 0.5; }
void main() {
  vShow = aLevel < 0.5 ? uLevels.x : aLevel < 1.5 ? uLevels.y : aLevel < 2.5 ? uLevels.z : uLevels.w;
  vD = 0.0;
  vHalf = 0.0;
  vY = position.y;
  vT = aT;
  vU = position.x / ${BOX_W.toFixed(1)};
  if (vShow < 0.004) {
    gl_Position = vec4(2.0, 2.0, 2.0, 1.0); // a kiritkított él a képen kívülre: nincs mit kitölteni
    return;
  }
  vec4 mv = viewMatrix * vec4(position.x, position.y * uH, position.z, 1.0);
  vec4 c = projectionMatrix * mv;
  vec2 p = px(c);
  vec2 a = p - px(clip(aPrev));
  vec2 b = px(clip(aNext)) - p;
  float la = length(a);
  float lb = length(b);
  a = la > 0.001 ? a / la : (lb > 0.001 ? b / lb : vec2(1.0, 0.0));
  b = lb > 0.001 ? b / lb : a;
  vec2 t = a + b;
  float lt = length(t);
  vec2 na = vec2(-a.y, a.x);
  vec2 n = lt > 0.25 ? vec2(-t.y, t.x) / lt : na;
  float miter = 1.0 / max(dot(n, na), 0.5);
  float w = mix(uWidth.x, uWidth.y, aT) * 0.5;
  float reach = w + 1.0;
  vec4 q = projectionMatrix * (mv + vec4(0.0, 0.0, uBias, 0.0));
  gl_Position = vec4((p + n * aSide * reach * miter) / (uRes * 0.5) * c.w, q.z / q.w * c.w, c.w);
  vD = aSide * reach;
  vHalf = w;
}`;

const LINE_FRAG = `
precision highp float;
uniform float uStyle;
uniform float uPlain;
uniform vec3 uColor;
uniform float uOpacity;
uniform vec3 uEdgeDark;
uniform vec3 uEdgeLight;
varying float vD;
varying float vHalf;
varying float vY;
varying float vT;
varying float vU;
varying float vShow;
${COLOR_GLSL}
void main() {
  float a = clamp(vHalf + 0.5 - abs(vD), 0.0, 1.0) * vShow * uOpacity;
  if (a < 0.004) discard;
  vec3 col = uColor;
  if (uPlain < 0.5) {
    float y = clamp(vY, 0.0, 1.0);
    if (uStyle > 1.5) {
      col = uByLevel > 0.5 ? mix(levelColor(0.4 + 0.46 * y), uBg, 0.35 * (1.0 - vT)) : timeColor(0.3 + 0.56 * rampT(vT));
    } else {
      vec3 base = uByLevel > 0.5 ? mix(levelColor(0.3 + 0.54 * y), uBg, 0.3 * (1.0 - vT)) : timeColor(mix(0.1, 0.8, rampT(vT)) + 0.035);
      float lum = dot(base, vec3(0.2126, 0.7152, 0.0722));
      vec3 edge = mix(mix(base, uEdgeLight, 0.3), mix(base, uEdgeDark, 0.45), smoothstep(0.24, 0.36, lum));
      col = mix(base, edge, 0.55 + 0.45 * vT);
    }
    col = mix(col, uBg, 0.68 * aside(vU));
  }
  gl_FragColor = vec4(col, a);
}`;

/** Egy vonallánc pontjai a térben (`y` a magasság aránya), mellé az idő (0–1) és a ritkítási szint. */
export interface Strip {
  points: Array<readonly [number, number, number]>;
  t: number | ((i: number) => number);
  level?: number;
}

/** A vonalláncok szalaggeometriája: pontonként két csúcs, a szomszédokkal (az irányt az árnyaló számolja a képen). */
export function stripArrays(strips: readonly Strip[]) {
  const n = strips.reduce((s, l) => s + l.points.length, 0);
  const pos = new Float32Array(n * 6);
  const prev = new Float32Array(n * 6);
  const next = new Float32Array(n * 6);
  const side = new Float32Array(n * 2);
  const time = new Float32Array(n * 2);
  const level = new Float32Array(n * 2);
  const index: number[] = [];
  let v = 0;
  for (const l of strips) {
    const last = l.points.length - 1;
    l.points.forEach((p, i) => {
      const before = l.points[Math.max(0, i - 1)]!;
      const after = l.points[Math.min(last, i + 1)]!;
      const t = typeof l.t === "number" ? l.t : l.t(i);
      for (const s of [-1, 1]) {
        pos.set(p, v * 3);
        prev.set(before, v * 3);
        next.set(after, v * 3);
        side[v] = s;
        time[v] = t;
        level[v] = l.level ?? 0;
        v++;
      }
      if (i < last) index.push(v - 2, v - 1, v, v - 1, v + 1, v);
    });
  }
  return { pos, prev, next, side, time, level, index };
}

/**
 * A háromszögek padló fölötti része (y ≥ 0). A padlót metsző háromszög pontosan a metszésvonalnál ér véget: az új csúcsok adatai a
 * két végpont közti arányos értékek. `attrs[0]` a hely (x, y, z); a visszaadott tömbök végén állnak az új csúcsok.
 */
export function clipAtFloor(attrs: ReadonlyArray<readonly [Float32Array, number]>, index: readonly number[]): { arrays: Float32Array[]; index: number[] } {
  const pos = attrs[0]![0];
  const count = pos.length / 3;
  const extra: number[][] = attrs.map(() => []);
  const made = new Map<number, number>();
  let next = count;
  const y = (v: number) => (v < count ? pos[v * 3 + 1]! : 0);
  /** Az `a` (fent) és a `b` (lent) közti él metszéspontja; egy élhez egy csúcs készül, a szomszéd háromszög ugyanazt kapja. */
  const cut = (a: number, b: number): number => {
    const key = a * count + b;
    const known = made.get(key);
    if (known !== undefined) return known;
    const f = y(a) / (y(a) - y(b));
    attrs.forEach(([array, size], k) => {
      for (let q = 0; q < size; q++) extra[k]!.push(array[a * size + q]! + (array[b * size + q]! - array[a * size + q]!) * f);
    });
    extra[0]![extra[0]!.length - 2] = 0;
    made.set(key, next);
    return next++;
  };
  const out: number[] = [];
  const poly: number[] = [];
  for (let i = 0; i < index.length; i += 3) {
    const a = index[i]!;
    const b = index[i + 1]!;
    const c = index[i + 2]!;
    const ya = y(a);
    const yb = y(b);
    const yc = y(c);
    if (ya <= 0 && yb <= 0 && yc <= 0) continue;
    if (ya >= 0 && yb >= 0 && yc >= 0) {
      out.push(a, b, c);
      continue;
    }
    poly.length = 0;
    for (const [p, q, yp, yq] of [
      [a, b, ya, yb],
      [b, c, yb, yc],
      [c, a, yc, ya],
    ] as const) {
      if (yp >= 0) poly.push(p);
      if (yp > 0 && yq < 0) poly.push(cut(p, q));
      else if (yp < 0 && yq > 0) poly.push(cut(q, p));
    }
    for (let k = 1; k + 1 < poly.length; k++) out.push(poly[0]!, poly[k]!, poly[k + 1]!);
  }
  return {
    arrays: attrs.map(([array], k) => {
      const all = new Float32Array(array.length + extra[k]!.length);
      all.set(array);
      all.set(extra[k]!, array.length);
      return all;
    }),
    index: out,
  };
}

/** A felület és a határoló falak tömbjei, a padlónál elmetszve. Ami végig a küszöb alatt van, kimarad. */
export function bodyArrays(m: WaterfallModel) {
  const { ns, nc, h } = m;
  const grid = ns * nc;
  const total = grid + nc * 2 + ns * 4;
  const pos = new Float32Array(total * 3);
  const grad = new Float32Array(total * 2);
  const wall = new Float32Array(total * 2);
  const time = new Float32Array(total);
  const top = new Float32Array(total);
  const index: number[] = [];
  const X = (i: number) => (BOX_W * i) / (nc - 1);
  const Z = (s: number) => BOX_D * timeU(m, m.t[s]!);
  const at = (s: number, i: number) => Math.max(0, h[s * nc + i]!);
  let v = 0;
  const put = (x: number, y: number, z: number, t: number, tp: number, g: readonly [number, number], w: readonly [number, number]) => {
    pos.set([x, y, z], v * 3);
    grad.set(g, v * 2);
    wall.set(w, v * 2);
    time[v] = t;
    top[v] = tp;
    v++;
  };
  // A lejtés a frekvencia mentén kissé simítva, hogy a fény a gerinceket mutassa, ne a mérés apró hullámait
  const R = Math.max(1, Math.round(nc / 160));
  for (let s = 0; s < ns; s++)
    for (let i = 0; i < nc; i++) {
      const i0 = Math.max(0, i - R);
      const i1 = Math.min(nc - 1, i + R);
      const s0 = Math.max(0, s - 1);
      const s1 = Math.min(ns - 1, s + 1);
      const gx = (at(s, i1) - at(s, i0)) / (X(i1) - X(i0));
      const gz = s1 > s0 ? (at(s1, i) - at(s0, i)) / (Z(s1) - Z(s0)) : 0;
      put(X(i), h[s * nc + i]!, Z(s), timeU(m, m.t[s]!), 1, [gx, gz], [0, 0]);
    }
  // A néző mindig elöl áll: előbb az elülső és a két oldalsó fal, utána a szeletek elölről hátrafelé
  const walls: number[] = [];
  const strip = (base: number, k: number) => walls.push(base + 2 * k - 2, base + 2 * k - 1, base + 2 * k, base + 2 * k, base + 2 * k - 1, base + 2 * k + 1);
  const front = v;
  const tf = timeU(m, m.t[ns - 1]!);
  for (let i = 0; i < nc; i++) {
    const y = h[(ns - 1) * nc + i]!;
    put(X(i), y, Z(ns - 1), tf, 1, [0, 0], [0, 1]);
    put(X(i), Math.min(0, y), Z(ns - 1), tf, 0, [0, 0], [0, 1]);
    if (i > 0) strip(front, i);
  }
  for (const [i, nx] of [
    [0, -1],
    [nc - 1, 1],
  ] as const) {
    const base = v;
    for (let s = 0; s < ns; s++) {
      const y = h[s * nc + i]!;
      const t = timeU(m, m.t[s]!);
      put(X(i), y, Z(s), t, 1, [0, 0], [nx, 0]);
      put(X(i), Math.min(0, y), Z(s), t, 0, [0, 0], [nx, 0]);
      if (s > 0) strip(base, s);
    }
  }
  for (let s = ns - 2; s >= 0; s--)
    for (let i = 0; i < nc - 1; i++) {
      const a = s * nc + i;
      const c = a + nc;
      index.push(a, c, a + 1, a + 1, c, c + 1);
    }
  const cut = clipAtFloor(
    [
      [pos, 3],
      [grad, 2],
      [wall, 2],
      [time, 1],
      [top, 1],
    ],
    walls.concat(index)
  );
  const [p3, g2, w2, t1, tp1] = cut.arrays as [Float32Array, Float32Array, Float32Array, Float32Array, Float32Array];
  return { pos: p3, grad: g2, wall: w2, time: t1, top: tp1, index: cut.index };
}

/** A „Csak élek” takaró függönyei: szeletenként egy fal a padlóig, a háttér színével, a padlónál elmetszve. */
export function curtainArrays(m: WaterfallModel) {
  const { ns, nc, h } = m;
  const pos = new Float32Array(ns * nc * 6);
  const index: number[] = [];
  // Elölről hátrafelé: a takart függönyök képpontjai kimaradnak
  for (let s = ns - 1; s >= 0; s--)
    for (let i = 0; i < nc; i++) {
      const v = (s * nc + i) * 2;
      const x = (BOX_W * i) / (nc - 1);
      const z = BOX_D * timeU(m, m.t[s]!);
      const y = h[s * nc + i]!;
      pos.set([x, y, z, x, Math.min(0, y), z], v * 3);
      if (i > 0) index.push(v - 2, v - 1, v, v, v - 1, v + 1);
    }
  const cut = clipAtFloor([[pos, 3]], index);
  return { pos: cut.arrays[0]!, index: cut.index };
}

/** Szeletenként egy él, ameddig a szelet a küszöb fölött van; a két vége pontosan a padlón áll. */
export function edgeStrips(m: WaterfallModel): Strip[] {
  const out: Strip[] = [];
  const X = (i: number) => (BOX_W * i) / (m.nc - 1);
  for (let s = 0; s < m.ns; s++) {
    const t = timeU(m, m.t[s]!);
    const z = BOX_D * t;
    const y = (i: number) => m.h[s * m.nc + i]!;
    /** Hol metszi a padlót a szelet az `i − 1`. és az `i`. oszlop között. */
    const floor = (i: number): [number, number, number] => [X(i - 1 + y(i - 1) / (y(i - 1) - y(i))), 0, z];
    let run: Array<[number, number, number]> = [];
    const flush = () => {
      if (run.length > 1) out.push({ points: run, t, level: lineLevel(s, m.ns) });
      run = [];
    };
    for (let i = 0; i < m.nc; i++) {
      if (y(i) > 0) {
        if (run.length === 0 && i > 0) run.push(floor(i));
        run.push([X(i), y(i), z]);
      } else if (run.length > 0) {
        run.push(floor(i));
        flush();
      }
    }
    flush();
  }
  return out;
}

/** Egy frekvencia gerince hátulról előre, `to` szeletig. */
export function ridgeStrip(m: WaterfallModel, u: number, to: number): Strip {
  const points: Array<[number, number, number]> = [];
  for (let s = 0; s <= to; s++) points.push([BOX_W * u, Math.max(0, heightAt(m, u, timeU(m, m.t[s]!))), BOX_D * timeU(m, m.t[s]!)]);
  return { points, t: 0 };
}

/* eslint-disable @typescript-eslint/no-explicit-any -- a three.js-hez nincs csomagolt típus */
interface LineMesh {
  mesh: any;
  uniforms: Record<string, { value: any }>;
}

export class WaterfallScene {
  private readonly T: any;
  private readonly renderer: any;
  private readonly scene: any;
  private readonly camera: any;
  private readonly lut: any;
  private readonly shared: Record<string, { value: any }>;
  private body: any = null;
  private curtains: any = null;
  private edges: LineMesh | null = null;
  private ridges: LineMesh | null = null;
  private cursorLines: LineMesh[] = [];
  private grid: { base: LineMesh[]; left: LineMesh[]; right: LineMesh[] } = { base: [], left: [], right: [] };
  private model: WaterfallModel | null = null;
  private look: WaterfallLook | null = null;
  private size = { w: 0, h: 0, ratio: 0 };

  /** Kivételt dob, ha nincs WebGL (ilyenkor az álló kép látszik). */
  constructor(three: ThreeRuntime, canvas: HTMLCanvasElement) {
    this.T = three as any;
    this.renderer = new this.T.WebGLRenderer({ canvas, antialias: true });
    this.scene = new this.T.Scene();
    this.camera = new this.T.PerspectiveCamera(FOV, 1, 0.3, 200);
    this.lut = new this.T.DataTexture(new Uint8Array(256 * 2 * 4), 256, 2, this.T.RGBAFormat);
    this.lut.magFilter = this.lut.minFilter = this.T.LinearFilter;
    const color = () => new this.T.Color(0, 0, 0);
    this.shared = {
      uLut: { value: this.lut },
      uBg: { value: color() },
      uByLevel: { value: 0 },
      uCursor: { value: -1 },
      uCursorHalf: { value: CURSOR_HALF_U },
      uStyle: { value: 0 },
      uH: { value: 1 },
      uEdgeDark: { value: color() },
      uEdgeLight: { value: color() },
      uRes: { value: new this.T.Vector2(1, 1) },
    };
  }

  private geometry(attrs: Record<string, [Float32Array, number]>, index: number[]): any {
    const g = new this.T.BufferGeometry();
    for (const [name, [array, size]] of Object.entries(attrs)) g.setAttribute(name, new this.T.BufferAttribute(array, size));
    g.setIndex(new this.T.BufferAttribute(new Uint32Array(index), 1));
    return g;
  }

  private add(geometry: any, material: any, order: number): any {
    const mesh = new this.T.Mesh(geometry, material);
    mesh.frustumCulled = false; // a magasságot az árnyaló adja, a befoglaló gömb nem érvényes
    mesh.renderOrder = order;
    this.scene.add(mesh);
    return mesh;
  }

  private drop(mesh: any): void {
    if (!mesh) return;
    this.scene.remove(mesh);
    mesh.geometry.dispose();
    mesh.material.dispose();
  }

  private lines(strips: readonly Strip[], order: number, own: { plain: boolean; width: [number, number]; opacity?: number; depth?: boolean; bias?: number }): LineMesh {
    const a = stripArrays(strips);
    const uniforms = {
      ...this.shared,
      uPlain: { value: own.plain ? 1 : 0 },
      uColor: { value: new this.T.Color(0, 0, 0) },
      uOpacity: { value: own.opacity ?? 1 },
      uWidth: { value: new this.T.Vector2(...own.width) },
      uBias: { value: own.bias ?? LINE_BIAS },
      uLevels: { value: new this.T.Vector4(1, 1, 1, 1) },
    };
    const material = new this.T.ShaderMaterial({
      uniforms,
      vertexShader: LINE_VERT,
      fragmentShader: LINE_FRAG,
      transparent: true,
      depthWrite: false,
      depthTest: own.depth ?? true,
      side: this.T.DoubleSide,
    });
    const geometry = this.geometry(
      { position: [a.pos, 3], aPrev: [a.prev, 3], aNext: [a.next, 3], aSide: [a.side, 1], aT: [a.time, 1], aLevel: [a.level, 1] },
      a.index
    );
    return { mesh: this.add(geometry, material, order), uniforms };
  }

  private bodyMaterial(): any {
    return new this.T.ShaderMaterial({
      uniforms: this.shared,
      vertexShader: BODY_VERT,
      fragmentShader: BODY_FRAG,
      side: this.T.DoubleSide,
    });
  }

  /** Új adat vagy tartomány: a teljes geometria. */
  setModel(m: WaterfallModel, ridges: readonly WaterfallRidge[]): void {
    this.clear();
    this.model = m;
    if (m.ns < 2) return;
    const b = bodyArrays(m);
    this.body = this.add(
      this.geometry({ position: [b.pos, 3], aGrad: [b.grad, 2], aWall: [b.wall, 2], aT: [b.time, 1], aTop: [b.top, 1] }, b.index),
      this.bodyMaterial(),
      0
    );
    this.edges = this.lines(edgeStrips(m), 2, { plain: false, width: [1, 1.35] });
    const named = ridges.map((r) => ({ u: freqU(m, r.hz), to: ridgeEnd(m, r.hz) })).filter((r) => r.to > 0);
    if (named.length > 0) this.ridges = this.lines(named.map((r) => ridgeStrip(m, r.u, r.to)), 3, { plain: true, width: [1.2, 1.2], opacity: 0.6, bias: 0.06 });
    this.buildGrid(m);
    if (this.look) this.setLook(this.look);
  }

  private buildGrid(m: WaterfallModel): void {
    const seg = (a: [number, number, number], b: [number, number, number]): Strip => ({ points: [a, b], t: 0 });
    const weak: Strip[] = [];
    const strong: Strip[] = [];
    for (const f of freqMarks(m.win.x)) {
      const x = BOX_W * freqU(m, f);
      const to = f === 100 || f === 1000 || f === 10000 ? strong : weak;
      to.push(seg([x, 0, 0], [x, 0, BOX_D]), seg([x, 0, -0.02], [x, 1, -0.02]));
    }
    const levels = levelMarks(m.win.y).map((db) => (db - m.win.y[0]) / (m.win.y[1] - m.win.y[0]));
    levels.forEach((y, i) => (i === levels.length - 1 ? strong : weak).push(seg([0, y, -0.02], [BOX_W, y, -0.02])));
    const times = timeMarks(m.win.t).map((ms) => timeU(m, ms));
    times.forEach((v, i) => (i === 0 ? strong : weak).push(seg([0, 0, BOX_D * v], [BOX_W, 0, BOX_D * v])));
    strong.push(seg([0, 0, BOX_D], [BOX_W, 0, BOX_D]));
    const wall = (x: number) => [...levels.map((y) => seg([x, y, 0], [x, y, BOX_D])), ...times.map((v) => seg([x, 0, BOX_D * v], [x, 1, BOX_D * v]))];
    const make = (s: Strip[]) => this.lines(s, 1, { plain: true, width: [1, 1], bias: 0 });
    this.grid = { base: [make(weak), make(strong)], left: [make(wall(0))], right: [make(wall(BOX_W))] };
  }

  /** Változat, skála, téma: csak az árnyalók értékei változnak (a „Csak élek” függönyei az első használatkor készülnek el). */
  setLook(look: WaterfallLook): void {
    this.look = look;
    const s = this.shared;
    s.uStyle!.value = WATERFALL_STYLES.indexOf(look.style);
    s.uByLevel!.value = look.colorBy === "level" ? 1 : 0;
    s.uBg!.value.set(look.bg);
    s.uEdgeDark!.value.set(look.edgeDark);
    s.uEdgeLight!.value.set(look.edgeLight);
    const data = this.lut.image.data as Uint8Array;
    [look.lut, look.timeLut].forEach((lut, row) => {
      for (let i = 0; i < 256; i++) {
        const n = parseInt(lut[Math.round((i / 255) * (lut.length - 1))]!.slice(1), 16);
        data.set([(n >> 16) & 255, (n >> 8) & 255, n & 255, 255], (row * 256 + i) * 4);
      }
    });
    this.lut.needsUpdate = true;
    this.renderer.setClearColor(new this.T.Color(look.bg), 1);
    const lines = look.style === "lines";
    if (lines && !this.curtains && this.model && this.model.ns > 1) {
      const c = curtainArrays(this.model);
      const n = c.pos.length / 3;
      this.curtains = this.add(
        this.geometry({ position: [c.pos, 3], aGrad: [new Float32Array(n * 2), 2], aWall: [new Float32Array(n * 2), 2], aT: [new Float32Array(n), 1], aTop: [new Float32Array(n), 1] }, c.index),
        this.bodyMaterial(),
        0
      );
    }
    if (this.curtains) this.curtains.visible = lines;
    if (this.body) this.body.visible = !lines;
    if (this.edges) {
      this.edges.mesh.visible = look.style !== "surface";
      this.edges.uniforms.uWidth!.value.set(lines ? 1.1 : 1, lines ? 1.7 : 1.35);
    }
    this.ridges?.uniforms.uColor!.value.set(look.ink);
    this.grid.base[0]?.uniforms.uColor!.value.set(look.grid);
    this.grid.base[1]?.uniforms.uColor!.value.set(look.gridStrong);
    for (const g of [...this.grid.left, ...this.grid.right]) g.uniforms.uColor!.value.set(look.grid);
    for (const c of this.cursorLines) c.uniforms.uColor!.value.set(look.accent);
  }

  /** A kurzor gerince (`u`: frekvencia, `v`: idő; 0–1); a többi elhalványul. */
  setCursor(cursor: { u: number; v: number } | null): void {
    this.cursorLines.forEach((c) => this.drop(c.mesh));
    this.cursorLines = [];
    const m = this.model;
    this.shared.uCursor!.value = cursor && m ? cursor.u : -1;
    if (this.ridges) this.ridges.mesh.visible = !cursor;
    if (!cursor || !m || m.ns < 2) return;
    const x = BOX_W * cursor.u;
    const z = BOX_D * cursor.v;
    this.cursorLines = [
      this.lines([{ points: [[x, 0, 0], [x, 0, BOX_D]], t: 0 }, { points: [[x, 0, z], [x, Math.max(0, heightAt(m, cursor.u, cursor.v)), z]], t: 0 }], 4, { plain: true, width: [1, 1], opacity: 0.7, depth: false }),
      this.lines([ridgeStrip(m, cursor.u, m.ns - 1)], 5, { plain: true, width: [1.8, 1.8], depth: false }),
    ];
    if (this.look) for (const c of this.cursorLines) c.uniforms.uColor!.value.set(this.look.accent);
  }

  /** Egy kép. `ratio`: képpont / CSS-képpont. */
  render(c: Placed, boxH: number, ratio: number): void {
    const { w, h } = c.vp;
    if (this.size.w !== w || this.size.h !== h || this.size.ratio !== ratio) {
      this.renderer.setPixelRatio(ratio);
      this.renderer.setSize(w, h, false);
      this.size = { w, h, ratio };
    }
    const cam = this.camera;
    cam.aspect = w / h;
    cam.near = Math.max(0.3, c.dist - 14);
    cam.far = c.dist + 16;
    cam.updateProjectionMatrix();
    cam.position.set(...c.pos);
    cam.up.set(0, 1, 0);
    cam.lookAt(...c.target);
    cam.updateMatrixWorld();
    this.shared.uH!.value = boxH;
    this.shared.uRes!.value.set(w * ratio, h * ratio);
    const left = labelsOnRight(c.az); // az oldalfal rácsa a túloldalon áll, a feliratok az innensőn
    for (const g of this.grid.left) g.mesh.visible = left;
    for (const g of this.grid.right) g.mesh.visible = !left;
    if (this.edges && this.look && this.model) {
      const a = levelAlphas(slicePitch(this.model, c), LINE_MIN_PX[this.look.style]);
      this.edges.uniforms.uLevels!.value.set(...a);
    }
    const scaled = [this.edges, this.ridges, ...this.cursorLines, ...this.grid.base, ...this.grid.left, ...this.grid.right].filter((l): l is LineMesh => l !== null);
    const widths = scaled.map((l) => l.uniforms.uWidth!.value.clone());
    scaled.forEach((l) => l.uniforms.uWidth!.value.multiplyScalar(ratio));
    this.renderer.render(this.scene, cam);
    scaled.forEach((l, i) => l.uniforms.uWidth!.value.copy(widths[i]));
  }

  /** Ugyanaz a kép más mérettel és színekkel, a megadott vászonra; utána a képernyőn lévő állapot visszaáll. */
  drawTo(ctx: CanvasRenderingContext2D, c: Placed, boxH: number, look: WaterfallLook, ratio: number): void {
    const before = this.look;
    this.setLook(look);
    this.render(c, boxH, ratio);
    ctx.drawImage(this.renderer.domElement, 0, 0, c.vp.w, c.vp.h);
    if (before) this.setLook(before);
    this.size = { w: 0, h: 0, ratio: 0 };
  }

  private clear(): void {
    this.drop(this.body);
    this.drop(this.curtains);
    this.drop(this.edges?.mesh);
    this.drop(this.ridges?.mesh);
    this.cursorLines.forEach((c) => this.drop(c.mesh));
    [...this.grid.base, ...this.grid.left, ...this.grid.right].forEach((g) => this.drop(g.mesh));
    this.body = this.curtains = this.edges = this.ridges = null;
    this.cursorLines = [];
    this.grid = { base: [], left: [], right: [] };
    this.shared.uCursor!.value = -1;
  }

  /** A videomemória és a WebGL-kapcsolat elengedése (a böngésző csak néhányat enged egyszerre). */
  dispose(): void {
    this.clear();
    this.lut.dispose();
    this.renderer.dispose();
    this.renderer.forceContextLoss?.();
  }
}
