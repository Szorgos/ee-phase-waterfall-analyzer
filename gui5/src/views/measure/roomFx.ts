/**
 * A szobarajz „Elnyelés” nézetének mozgó látványa: izzó foltok, a hang útja és a felkerülő panelek.
 *
 * Csak a kapott adatot rajzolja: a foltok a sugárkövetés rácsából, az utak a `roomPaths.ts`-ből, a panel hatása az
 * újraszámolt térképből jön. A látvány alapja a tulajdonos AI Studióban készült terve (2026-12-26).
 * three.js r128, WebGL; a mozgás időalapú, a csökkentett mozgás azonnali végállapotot ad.
 */
import type { SoundPath } from "@/dsp/roomPaths";
import type { PanelLook, RayFace, Treatment } from "@/dsp/roomRays";

/* eslint-disable @typescript-eslint/no-explicit-any */
type Any = any;
type V3 = readonly [number, number, number];

const FLASHES = 6;
/** A hangimpulzus lassított sebessége (m/s) és két impulzus közt a legkisebb út (m). */
const PULSE = 1.85;
const cycleOf = (total: number) => Math.max(total + 2.2, 5.8);

const HEAT_VERTEX = `
varying vec2 vUv; varying vec3 vPos;
void main() { vUv = uv; vec4 p = modelMatrix * vec4(position, 1.0); vPos = p.xyz; gl_Position = projectionMatrix * viewMatrix * p; }`;

/** A rács harmadfokú B-spline simítással, négy mintából. R: az összevetés alapja, G: a mostani érték. */
const HEAT_FRAGMENT = `
uniform sampler2D uMap; uniform vec2 uSize; uniform float uRise; uniform float uFade;
uniform float uTime; uniform float uIgnite; uniform float uMix; uniform float uCalm; uniform float uLight;
uniform vec4 uFlash[${FLASHES}];
varying vec2 vUv; varying vec3 vPos;
vec4 cubic(float v) {
  vec4 n = vec4(1.0, 2.0, 3.0, 4.0) - v; vec4 s = n * n * n;
  float x = s.x; float y = s.y - 4.0 * s.x; float z = s.z - 4.0 * s.y + 6.0 * s.x;
  return vec4(x, y, z, 6.0 - x - y - z) / 6.0;
}
float read(vec2 p) { vec2 c = texture2D(uMap, p / uSize).rg; return mix(c.r, c.g, uMix); }
float heat(vec2 uv) {
  vec2 t = uv * uSize - 0.5; vec2 f = fract(t); t -= f;
  vec4 x = cubic(f.x); vec4 y = cubic(f.y);
  vec4 s = vec4(x.xz + x.yw, y.xz + y.yw);
  vec4 o = t.xxyy + vec2(-0.5, 1.5).xyxy + vec4(x.yw, y.yw) / s;
  float a = s.x / (s.x + s.y); float b = s.z / (s.z + s.w);
  return mix(mix(read(o.yw), read(o.xw), a), mix(read(o.yz), read(o.xz), a), b);
}
void main() {
  if (vUv.y < vUv.x * uRise) discard;
  vec2 flow = vec2(sin(vPos.y * 2.1 + vPos.z * 1.4 + uTime * 0.65), cos(vPos.x * 1.9 - vPos.y * 1.6 + uTime * 0.55)) * 0.0055 * (1.0 - uCalm);
  float raw = heat(clamp(vUv + flow, 0.0, 1.0));
  float start = (1.0 - raw) * 0.72;
  float h = raw * smoothstep(start, start + 0.28, uIgnite) * (1.0 + 0.036 * (1.0 - uCalm) * sin(uTime * 1.45 + vPos.x * 0.85 + vPos.z * 0.65));
  float flash = 0.0;
  for (int i = 0; i < ${FLASHES}; i++) { vec3 d = vPos - uFlash[i].xyz; flash += uFlash[i].w * exp(-dot(d, d) * 5.8); }
  h = clamp(h + flash * 0.3, 0.0, 1.15);
  vec3 weak = mix(vec3(1.0, 0.90, 0.48), vec3(0.95, 0.72, 0.14), uLight);
  vec3 mid = mix(vec3(1.0, 0.50, 0.08), vec3(0.92, 0.39, 0.05), uLight);
  vec3 strong = mix(vec3(0.96, 0.14, 0.07), vec3(0.82, 0.10, 0.06), uLight);
  vec3 core = mix(vec3(1.0, 0.36, 0.16), vec3(0.95, 0.24, 0.10), uLight);
  vec3 c = mix(weak, mid, smoothstep(0.08, 0.44, h));
  c = mix(c, strong, smoothstep(0.42, 0.78, h));
  c = mix(c, core, smoothstep(0.78, 1.12, h)) + vec3(1.0, 0.84, 0.45) * flash * 0.5;
  float a = smoothstep(0.025, 0.26, h) * mix(0.24, 0.84, smoothstep(0.08, 0.92, h)) + flash * 0.25;
  a = clamp(a, 0.0, 0.9) * uFade;
  if (a < 0.005) discard;
  gl_FragColor = vec4(c, a);
}`;

const RAY_VERTEX = `
attribute vec3 aDir; attribute vec4 aWay; attribute vec4 aKind; attribute float aSide;
uniform float uChosen; uniform float uBefore; uniform float uSel; uniform float uWeak;
varying float vSide; varying vec4 vWay; varying vec3 vLook;
void main() {
  // aWay: megtett út, teljes út, a gyengítés helye, fázis; aKind: hely, erő, gyengítés, közvetlen-e
  float now = step(abs(aKind.x - uChosen), 0.5); float was = step(abs(aKind.x - uBefore), 0.5);
  float sel = mix(was, now, uSel);
  float after = smoothstep(aWay.z - 0.04, aWay.z + 0.14, aWay.x);
  float left = mix(1.0, mix(1.0, aKind.z, uWeak), after);
  vSide = aSide; vWay = aWay; vLook = vec3(sel, aKind.w, (0.45 + 0.55 * aKind.y) * left);
  float r = mix(mix(0.0085, 0.019, sel), 0.0145, aKind.w) * mix(0.4, 1.0, left);
  vec4 p = modelMatrix * vec4(position, 1.0);
  vec3 side = cross(normalize(aDir), normalize(cameraPosition - p.xyz));
  p.xyz += side / max(length(side), 1e-4) * aSide * r;
  gl_Position = projectionMatrix * viewMatrix * p;
}`;

const RAY_FRAGMENT = `
uniform float uTime; uniform float uCalm; uniform float uLight;
varying float vSide; varying vec4 vWay; varying vec3 vLook;
void main() {
  float e = vSide * vSide;
  float profile = exp(-e * 5.2) + exp(-e * 1.8) * 0.42;
  float ends = smoothstep(0.0, 0.14, vWay.x) * smoothstep(0.0, 0.16, vWay.y - vWay.x);
  float cycle = max(vWay.y + 2.2, 5.8);
  float head = mod(uTime * ${PULSE.toFixed(2)} + vWay.w * cycle, cycle);
  float behind = head - vWay.x;
  float wave = (smoothstep(1.35, 0.0, behind) * smoothstep(-0.14, 0.02, behind) * 0.65 + exp(-pow(behind / 0.14, 2.0)) * 1.15) * (1.0 - uCalm);
  vec3 straight = mix(vec3(0.38, 0.84, 1.0), vec3(0.04, 0.48, 0.68), uLight);
  vec3 bounced = mix(mix(vec3(1.0, 0.58, 0.24), vec3(1.0, 0.78, 0.20), vLook.x), mix(vec3(0.82, 0.36, 0.08), vec3(0.88, 0.46, 0.04), vLook.x), uLight);
  vec3 c = mix(mix(bounced, straight, vLook.y), mix(vec3(1.0, 0.94, 0.74), vec3(0.82, 0.97, 1.0), vLook.y), clamp(wave * 0.58, 0.0, 0.85) * (1.0 - uLight));
  float guide = mix(mix(0.11, 0.42, vLook.x), 0.34, vLook.y) * mix(1.0, 1.7, uCalm);
  float a = clamp(profile * (guide + wave * mix(0.45, 1.05, vLook.x)) * vLook.z * ends, 0.0, 0.96);
  if (a < 0.008) discard;
  gl_FragColor = vec4(c, a);
}`;

const ease = (x: number) => 1 - (1 - Math.min(1, Math.max(0, x))) ** 3;
/** A panel érkezése: gyorsulva a falhoz ér (ekkor csattan), majd egy kicsit visszapattan és megül. */
const LAND = 0.6;
const flight = (t: number) => (t < LAND ? 1 - (t / LAND) ** 2 : 0.07 * Math.sin((Math.PI * (t - LAND)) / (1 - LAND)) * (1 - (t - LAND) / (1 - LAND)));

/** Szövet- és habminta kódból, képfájl nélkül: [szín, dombor]. */
function weave(THREE: Any, foam: boolean): [Any, Any] {
  const n = 256;
  return [false, true].map((bump) => {
    const cv = document.createElement("canvas");
    cv.width = cv.height = n;
    const c = cv.getContext("2d");
    const step = foam ? 2 : 4;
    let seed = 1337;
    for (let y = 0; c && y < n; y += step) {
      for (let x = 0; x < n; x += step) {
        seed = (seed * 16807) % 2147483647;
        const r = seed / 2147483647 - 0.5;
        const thread = foam ? (r < -0.28 ? -40 : r * 20) : ((x + y) / step) % 2 === 0 ? 26 : -14;
        const tone = Math.round((bump ? 128 : 205) + thread + r * 16);
        c.fillStyle = `rgb(${tone},${tone},${tone})`;
        c.fillRect(x, y, step, step);
      }
    }
    const t = new THREE.CanvasTexture(cv);
    t.wrapS = t.wrapT = THREE.RepeatWrapping;
    t.repeat.set(foam ? 3 : 4, foam ? 3 : 4);
    return t;
  }) as [Any, Any];
}

/** Egy visszaverődés: ott villan fel a folt, amikor az impulzus odaér. */
interface Bounce {
  at: Any;
  dist: number;
  total: number;
  phase: number;
  power: number;
  weak: number;
  spot: number;
  seen: number;
}

interface Panel {
  key: string;
  group: Any;
  body: Any;
  shadow: Any;
  /** Fénykeret és szétfutó fényhullám a megérkezéskor; `spark`: 1-ről 0-ra lecsengő ereje. */
  frame: Any;
  wave: Any;
  spark: number;
  middle: Any;
  at: number;
  out: boolean;
  free: Array<{ dispose(): void }>;
}
export interface FxFace {
  face: RayFace;
  /** Padlónál és mennyezetnél a szoba alaprajza (m); másnál a teljes lap látszik. */
  outline?: readonly { x: number; y: number }[];
}

export function createRoomFx(THREE: Any, parent: Any, look: { light: boolean; calm: boolean }) {
  const root = new THREE.Group();
  const [heats, rays, panels] = [new THREE.Group(), new THREE.Group(), new THREE.Group()];
  root.add(heats, panels, rays);
  parent.add(root);
  const v3 = (p: V3) => new THREE.Vector3(p[0], p[2], p[1]);
  const U = {
    uTime: { value: 0 },
    uIgnite: { value: look.calm ? 1 : 0 },
    uMix: { value: 1 },
    uCalm: { value: look.calm ? 1 : 0 },
    uLight: { value: look.light ? 1 : 0 },
    uFlash: { value: Array.from({ length: FLASHES }, () => new THREE.Vector4(0, 0, 0, 0)) },
    uChosen: { value: 0 },
    uBefore: { value: 0 },
    uSel: { value: 1 },
    uWeak: { value: 1 },
  };
  type Cell = { f: RayFace; map: Any; data: Uint8Array; mat: Any; mid: Any; n: Any };
  let cells: Cell[] = [];
  let ground: Float32Array | null = null;
  let shown: Float32Array | null = null;
  let goal: Float32Array | null = null;
  let blend = 1;
  let slider = 1;
  let calm = look.calm;
  let playing = true;
  let bouncing: Bounce[] = [];
  let list: Panel[] = [];
  let dirty = true;
  const cloths = new Map<boolean, [Any, Any]>();
  const cloth = (foam: boolean) => cloths.get(foam) ?? (cloths.set(foam, weave(THREE, foam)), cloths.get(foam)!);

  const clear = (g: Any) => {
    for (const m of [...g.children]) {
      m.geometry.dispose();
      m.material.dispose();
      g.remove(m);
    }
  };
  /** A két réteg a textúrába: R az összevetés alapja, G a mostani. */
  const write = (from: Float32Array, to: Float32Array) => {
    let k = 0;
    for (const c of cells) {
      for (let i = 0; i < c.f.pu * c.f.pv; i++, k++) {
        c.data[i * 4] = Math.round(255 * from[k]!);
        c.data[i * 4 + 1] = Math.round(255 * to[k]!);
      }
      c.map.needsUpdate = true;
    }
  };
  /** Nyugalomban a csúszka a panel nélküli és a mostani állapot közt mozog. */
  const settle = () => {
    if (!goal) return;
    shown = goal;
    write(ground ?? goal, goal);
    U.uMix.value = slider;
  };

  const ridges = (w: number, h: number, depth: number) => {
    // Ékek 2 × 2 csempén, csempénként váltakozó irányban
    const pos: number[] = [];
    const quad = (a: number[], b: number[], c: number[], d: number[]) => pos.push(...a, ...b, ...c, ...a, ...c, ...d);
    const base = 0.02;
    const n = 5;
    for (const [i, j] of [[0, 0], [1, 0], [0, 1], [1, 1]] as const) {
      const [x0, y0, tw, th] = [-w / 2 + (i * w) / 2, -h / 2 + (j * h) / 2, w / 2, h / 2];
      const flat = (i + j) % 2 === 0;
      const P = (s: number, l: number, z: number) => (flat ? [x0 + s * tw, y0 + l * th, z] : [x0 + (1 - l) * tw, y0 + s * th, z]);
      for (let k = 0; k < n; k++) {
        const [a, m, b] = [k / n, (k + 0.5) / n, (k + 1) / n];
        quad(P(a, 0, base), P(m, 0, depth), P(m, 1, depth), P(a, 1, base));
        quad(P(m, 0, depth), P(b, 0, base), P(b, 1, base), P(m, 1, depth));
        pos.push(...P(a, 0, base), ...P(b, 0, base), ...P(m, 0, depth), ...P(b, 1, base), ...P(a, 1, base), ...P(m, 1, depth));
      }
    }
    const [x, y] = [w / 2, h / 2];
    quad([-x, -y, 0], [x, -y, 0], [x, -y, base], [-x, -y, base]);
    quad([x, y, 0], [-x, y, 0], [-x, y, base], [x, y, base]);
    quad([x, -y, 0], [x, y, 0], [x, y, base], [x, -y, base]);
    quad([-x, y, 0], [-x, -y, 0], [-x, -y, base], [-x, y, base]);
    quad([-x, y, 0], [x, y, 0], [x, -y, 0], [-x, -y, 0]);
    const g = new THREE.BufferGeometry();
    g.setAttribute("position", new THREE.Float32BufferAttribute(pos, 3));
    g.setAttribute("uv", new THREE.Float32BufferAttribute(Array.from({ length: pos.length / 3 }, (_, q) => [pos[q * 3]! / w + 0.5, pos[q * 3 + 1]! / h + 0.5]).flat(), 2));
    g.computeVertexNormals();
    return g;
  };
  const board = (w: number, h: number, depth: number) => {
    const q = Math.min(0.014, depth * 0.24);
    const s = new THREE.Shape([[-1, -1], [1, -1], [1, 1], [-1, 1]].map(([a, b]) => new THREE.Vector2(a! * (w / 2 - q), b! * (h / 2 - q))));
    const g = new THREE.ExtrudeGeometry(s, { depth: Math.max(0.004, depth - 2 * q), bevelEnabled: true, bevelThickness: q, bevelSize: q, bevelSegments: 2 });
    g.translate(0, 0, q);
    return g;
  };
  const drape = (w: number, h: number) => {
    const g = new THREE.PlaneGeometry(w, h, 90, 1);
    const p = g.attributes.position;
    for (let i = 0; i < p.count; i++) p.setZ(i, 0.022 * Math.sin((p.getX(i) / w) * 2 * Math.PI * 9));
    g.computeVertexNormals();
    return g;
  };

  const build = (t: Treatment, key: string): Panel => {
    const { kind, cm, gapCm }: PanelLook = t.look ?? { kind: "fabric", cm: 5, gapCm: 0 };
    const [depth, gap] = [cm / 100, gapCm / 100];
    const free: Panel["free"] = [];
    const own = <G extends { dispose(): void }>(g: G): G => (free.push(g), g);
    const mat = (color: number, extra: object = {}) => own(new THREE.MeshStandardMaterial({ color: new THREE.Color(color).convertSRGBToLinear(), roughness: 0.92, ...extra }));
    const group = new THREE.Group();
    const n = v3(t.n);
    const u = v3(t.u);
    const v = new THREE.Vector3().crossVectors(n, u);
    group.quaternion.setFromRotationMatrix(new THREE.Matrix4().makeBasis(u, v, n));
    group.position.copy(v3([0, 1, 2].map((k) => t.o[k]! + (t.u[k]! * t.U) / 2 + (t.v[k]! * t.V) / 2) as [number, number, number]));

    const soft = document.createElement("canvas");
    soft.width = soft.height = 128;
    const c = soft.getContext("2d");
    if (c) {
      const g = c.createRadialGradient(64, 64, 22, 64, 64, 64);
      g?.addColorStop?.(0, "rgba(8,6,5,0.75)");
      g?.addColorStop?.(0.65, "rgba(8,6,5,0.42)");
      g?.addColorStop?.(1, "rgba(8,6,5,0)");
      c.fillStyle = g;
      c.fillRect(0, 0, 128, 128);
    }
    const shadow = new THREE.Mesh(own(new THREE.PlaneGeometry(t.U * 1.26, t.V * 1.26)), own(new THREE.MeshBasicMaterial({ map: own(new THREE.CanvasTexture(soft)), transparent: true, opacity: 0, depthWrite: false })));
    shadow.position.z = 0.012;
    shadow.renderOrder = 3;
    const body = new THREE.Group();
    group.add(shadow, body);
    const foam = kind === "foam";
    const [map, bumpMap] = cloth(foam);
    const paint = { fabric: 0xcdb69c, foam: 0x8b8580, curtain: 0xa8674a, rug: 0x9a7f63 }[kind];
    const face = new THREE.Mesh(
      own(foam ? ridges(t.U, t.V, Math.max(0.05, depth)) : kind === "curtain" ? drape(t.U, t.V) : board(t.U, t.V, Math.max(0.012, depth))),
      // Enyhe saját fény, hogy a fénytől elforduló falon se olvadjon a fal színébe
      mat(paint, { map, bumpMap, bumpScale: 0.008, side: THREE.DoubleSide, emissive: new THREE.Color(paint).convertSRGBToLinear(), emissiveMap: map, emissiveIntensity: kind === "foam" ? 0.12 : 0.3 })
    );
    face.position.z = gap + 0.014;
    face.castShadow = face.receiveShadow = true;
    body.add(face);
    if (gap > 0.005 && kind === "fabric") {
      // Távtartók a légrésben
      const rod = own(new THREE.CylinderGeometry(0.011, 0.011, gap, 10));
      rod.rotateX(Math.PI / 2);
      const metal = mat(0xb9b2a8, { roughness: 0.35, metalness: 0.5 });
      for (const [a, b] of [[-1, -1], [1, -1], [-1, 1], [1, 1]] as const) {
        const m = new THREE.Mesh(rod, metal);
        m.position.set(a * t.U * 0.37, b * t.V * 0.37, gap / 2 + 0.01);
        body.add(m);
      }
    }
    const gold = () => own(new THREE.MeshBasicMaterial({ color: 0xffc21a, transparent: true, opacity: 0, depthWrite: false, side: THREE.DoubleSide, blending: look.light ? THREE.NormalBlending : THREE.AdditiveBlending }));
    const hollow = (w: number, h: number, edge: number) => {
      const s = new THREE.Shape([[-1, -1], [1, -1], [1, 1], [-1, 1]].map(([a, b]) => new THREE.Vector2((a! * w) / 2 + a! * edge, (b! * h) / 2 + b! * edge)));
      s.holes.push(new THREE.Path([[-1, -1], [-1, 1], [1, 1], [1, -1]].map(([a, b]) => new THREE.Vector2((a! * w) / 2, (b! * h) / 2))));
      return own(new THREE.ShapeGeometry(s));
    };
    const frame = new THREE.Mesh(hollow(t.U, t.V, 0.035), gold());
    frame.position.z = gap + depth + 0.02;
    const wave = new THREE.Mesh(hollow(t.U, t.V, 0.05), gold());
    wave.position.z = 0.02;
    frame.renderOrder = wave.renderOrder = 9;
    frame.visible = wave.visible = false;
    group.add(frame, wave);
    panels.add(group);
    return { key, group, body, shadow, frame, wave, spark: 0, middle: group.position.clone().addScaledVector(n, 0.05), at: calm ? 1 : 0, out: false, free };
  };
  const pose = (p: Panel) => {
    const s = ease(slider);
    const away = p.out ? 1 - ease(p.at) : flight(p.at);
    p.group.visible = p.at > 0.01 && slider > 0.01;
    p.body.position.z = away * 1.15 + (1 - s) * 0.42;
    p.body.rotation.x = p.out ? 0 : -0.55 * Math.max(0, 1 - p.at / LAND);
    p.body.scale.setScalar(Math.min(1, 0.55 + p.at * 1.4) * (0.94 + 0.06 * s));
    p.shadow.material.opacity = Math.max(0, 1 - away) ** 2.2 * s * (look.light ? 0.45 : 0.75);
    p.frame.visible = p.wave.visible = p.spark > 0;
    p.frame.material.opacity = p.spark ** 1.5;
    p.wave.scale.setScalar(1 + (1 - p.spark) ** 0.7 * 1.3);
    p.wave.material.opacity = 0.85 * p.spark ** 2;
  };
  const drop = (p: Panel) => {
    panels.remove(p.group);
    for (const f of p.free) f.dispose();
    list = list.filter((q) => q !== p);
  };

  return {
    /** Új felületek; a foltok ezután a `heat` hívással jönnek. */
    faces(faces: readonly FxFace[]) {
      clear(heats);
      for (const c of cells) c.map.dispose();
      cells = faces.map(({ face: f, outline }) => {
        const data = new Uint8Array(f.pu * f.pv * 4).fill(255);
        const map = new THREE.DataTexture(data, f.pu, f.pv, THREE.RGBAFormat);
        map.minFilter = map.magFilter = THREE.LinearFilter;
        let g: Any;
        const lift = 0.006;
        if (outline) {
          g = new THREE.ShapeGeometry(new THREE.Shape(outline.map((p) => new THREE.Vector2(p.x, p.y))));
          const p = g.attributes.position;
          for (let i = 0; i < p.count; i++) {
            const [x, y] = [p.getX(i), p.getY(i)];
            g.attributes.uv.setXY(i, (x - f.o[0]) / f.U, (y - f.o[1]) / f.V);
            p.setXYZ(i, x, f.o[2] + f.n[2] * lift, y);
          }
        } else {
          const at = (a: number, b: number) => v3([0, 1, 2].map((k) => f.o[k]! + f.u[k]! * a + f.v[k]! * b + f.n[k]! * lift) as [number, number, number]).toArray();
          g = new THREE.BufferGeometry();
          g.setAttribute("position", new THREE.Float32BufferAttribute([...at(0, 0), ...at(f.U, 0), ...at(f.U, f.V), ...at(0, f.V)], 3));
          g.setAttribute("uv", new THREE.Float32BufferAttribute([0, 0, 1, 0, 1, 1, 0, 1], 2));
          g.setIndex([0, 1, 2, 0, 2, 3]);
        }
        const mat = new THREE.ShaderMaterial({
          vertexShader: HEAT_VERTEX,
          fragmentShader: HEAT_FRAGMENT,
          transparent: true,
          depthWrite: false,
          side: THREE.DoubleSide,
          uniforms: { ...U, uMap: { value: map }, uSize: { value: new THREE.Vector2(f.pu, f.pv) }, uRise: { value: (f.rise * f.U) / f.V }, uFade: { value: 1 } },
        });
        const mesh = new THREE.Mesh(g, mat);
        mesh.renderOrder = 2;
        heats.add(mesh);
        const mid = v3([0, 1, 2].map((k) => f.o[k]! + (f.u[k]! * f.U) / 2 + (f.v[k]! * f.V) / 2) as [number, number, number]);
        return { f, map, data, mat, mid, n: v3(f.n) };
      });
      shown = goal = ground = null;
      dirty = true;
    },
    /** A foltok 0–1 erőssége a felületek sorrendjében; `before`: a panelek nélküli állapot, ha van panel. */
    heat(now: Float32Array, before: Float32Array | null) {
      const first = goal === null;
      const from = first ? now : shown!.map((v, i) => v + (goal![i]! - v) * (blend < 1 ? ease(blend) : 1));
      ground = before;
      goal = now;
      if (first || calm) {
        blend = 1;
        U.uIgnite.value = calm ? 1 : 0;
        settle();
      } else {
        shown = from;
        blend = 0;
        write(from, now);
        U.uMix.value = 0;
      }
      dirty = true;
    },
    paths(paths: readonly SoundPath[]) {
      clear(rays);
      bouncing = [];
      const pos: number[] = [];
      const dir: number[] = [];
      const way: number[] = [];
      const kind: number[] = [];
      const side: number[] = [];
      const index: number[] = [];
      const bounces: Bounce[] = [];
      paths.forEach((p, i) => {
        const pts = p.points.map((q) => v3(q));
        const dist = [0];
        for (let k = 1; k < pts.length; k++) dist.push(dist[k - 1]! + pts[k].distanceTo(pts[k - 1]));
        const total = dist.at(-1)!;
        const straight = pts.length === 2;
        const phase = straight ? 0 : (i * 0.37) % 1;
        const weakAt = p.weaken < 1 ? dist[p.weakenAt]! : 999;
        for (let k = 0; k < pts.length - 1; k++) {
          const d = pts[k + 1].clone().sub(pts[k]);
          const len = d.length();
          if (len < 1e-3) continue;
          const steps = Math.min(10, Math.max(2, Math.ceil(len / 0.4)));
          for (let s = 0; s <= steps; s++) {
            const q = pts[k].clone().addScaledVector(d, s / steps);
            const v = pos.length / 3;
            for (const e of [-1, 1]) {
              pos.push(q.x, q.y, q.z);
              dir.push(d.x / len, d.y / len, d.z / len);
              way.push(dist[k]! + (len * s) / steps, total, weakAt, phase);
              kind.push(p.spot, p.level, p.weaken, straight ? 1 : 0);
              side.push(e);
            }
            if (s > 0) index.push(v - 2, v - 1, v, v - 1, v + 1, v);
          }
          if (k > 0) bounces.push({ at: pts[k], dist: dist[k]!, total, phase, power: p.level, weak: k === p.weakenAt ? p.weaken : 1, spot: p.spot, seen: -1 });
        }
      });
      if (pos.length === 0) return;
      const g = new THREE.BufferGeometry();
      for (const [name, data, size] of [["position", pos, 3], ["aDir", dir, 3], ["aWay", way, 4], ["aKind", kind, 4], ["aSide", side, 1]] as const) g.setAttribute(name, new THREE.Float32BufferAttribute(data, size));
      g.setIndex(index);
      const mesh = new THREE.Mesh(g, new THREE.ShaderMaterial({ vertexShader: RAY_VERTEX, fragmentShader: RAY_FRAGMENT, transparent: true, depthWrite: false, side: THREE.DoubleSide, blending: look.light ? THREE.NormalBlending : THREE.AdditiveBlending, uniforms: U }));
      mesh.renderOrder = 8;
      mesh.frustumCulled = false;
      rays.add(mesh);
      bouncing = bounces;
      dirty = true;
    },
    panels(next: readonly Treatment[]) {
      const keys = next.map((t) => JSON.stringify([t.o, t.n, t.look]));
      for (const p of [...list]) if (!keys.includes(p.key)) calm ? drop(p) : (p.out = true);
      next.forEach((t, i) => {
        const have = list.find((p) => p.key === keys[i]);
        if (have) have.out = false;
        else {
          list.push(build(t, keys[i]!));
          if (!calm) U.uWeak.value = 0;
        }
      });
      list.forEach(pose);
      dirty = true;
    },
    choose(spot: number) {
      if (U.uChosen.value === spot) return;
      U.uBefore.value = U.uChosen.value;
      U.uChosen.value = spot;
      U.uSel.value = calm ? 1 : 0;
      dirty = true;
    },
    /** 0: panelek nélkül, 1: panelekkel. */
    compare(value: number) {
      slider = value;
      if (blend >= 1) {
        U.uMix.value = value;
        U.uWeak.value = value;
      }
      list.forEach(pose);
      dirty = true;
    },
    motion(play: boolean, still: boolean) {
      playing = play;
      if (still === calm) return;
      calm = still;
      U.uCalm.value = still ? 1 : 0;
      if (still) {
        U.uIgnite.value = U.uSel.value = blend = 1;
        for (const f of U.uFlash.value) f.w = 0;
        for (const p of [...list]) {
          if (p.out) drop(p);
          else pose(Object.assign(p, { at: 1, spark: 0 }));
        }
        U.uWeak.value = slider;
        settle();
      }
      dirty = true;
    },
    /** A kamera felőli lapok halványabbak, hogy a szoba belseje látszódjon. */
    facing(camera: Any) {
      for (const c of cells) {
        const away = c.n.dot(camera.position.clone().sub(c.mid)) <= 0;
        c.mat.uniforms.uFade.value = away ? 0.72 : 1;
      }
    },
    /** Léptetés; `true`, ha még van mit mozgatni. A `solid` jelzi, hogy az árnyékot is újra kell számolni. */
    tick(dt: number): { more: boolean; solid: boolean } {
      dirty = false;
      let more = playing && !calm;
      let solid = false;
      const go = (u: { value: number }, speed: number, to = 1) => {
        if (u.value >= to) return;
        u.value = Math.min(to, u.value + dt * speed);
        more = true;
      };
      if (goal) go(U.uIgnite, 0.85);
      go(U.uSel, 4);
      // A folt akkor kezd halványodni, amikor a panel már a falhoz ért
      const landing = list.some((p) => !p.out && p.at < LAND);
      if (blend < 1) {
        if (!landing) blend = Math.min(1, blend + dt / 0.95);
        more = true;
        if (blend < 1) U.uMix.value = ease(blend);
        else settle();
      }
      for (const p of [...list]) {
        if (p.out ? p.at > 0 : p.at < 1) {
          const before = p.at;
          p.at = Math.min(1, Math.max(0, p.at + (p.out ? -dt / 0.6 : dt / 1.05)));
          if (!p.out && before < LAND && p.at >= LAND) {
            p.spark = 1;
            const f = U.uFlash.value.reduce((m: Any, q: Any) => (q.w < m.w ? q : m));
            f.set(p.middle.x, p.middle.y, p.middle.z, 1.1);
          }
          pose(p);
          more = solid = true;
          if (p.out && p.at === 0) drop(p);
        }
        if (p.spark > 0) {
          p.spark = Math.max(0, p.spark - dt / 1.1);
          pose(p);
          more = true;
        }
      }
      if (list.every((p) => p.out || p.at > 0.6)) go(U.uWeak, 1.2, slider);
      if (playing && !calm) {
        U.uTime.value += dt;
        for (const b of bouncing) {
          const cycle = cycleOf(b.total);
          const way = U.uTime.value * PULSE + b.phase * cycle;
          const turn = Math.floor(way / cycle);
          const past = way - turn * cycle - b.dist;
          if (past < 0 || past > 0.4 || b.seen === turn) continue;
          b.seen = turn;
          const f = U.uFlash.value.reduce((m: Any, q: Any) => (q.w < m.w ? q : m));
          f.set(b.at.x, b.at.y, b.at.z, (b.spot === U.uChosen.value ? 0.8 : 0.3) * b.power * (1 + (b.weak - 1) * U.uWeak.value));
        }
      }
      for (const f of U.uFlash.value) {
        if (f.w === 0) continue;
        f.w = f.w * Math.exp(-3.4 * dt);
        if (f.w < 0.004) f.w = 0;
        more = true;
      }
      return { more, solid };
    },
    needsFrame: () => dirty || (playing && !calm),
    dispose() {
      clear(heats);
      clear(rays);
      for (const c of cells) c.map.dispose();
      for (const p of [...list]) drop(p);
      for (const pair of cloths.values()) for (const t of pair) t.dispose();
      parent.remove(root);
    },
  };
}
export type RoomFx = ReturnType<typeof createRoomFx>;
