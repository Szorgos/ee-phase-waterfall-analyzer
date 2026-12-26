/**
 * „Bármilyen alak · 3D”: a szoba térben, a falakkal, a ferde mennyezettel, a hangfalakkal és a bútorokkal. Húzással
 * forgatható, görgővel nagyítható; a hangfal, a hallgató és a bútor megfogható, és a padlón arrébb húzható. A kamera
 * felőli falak átlátszók. Csak akkor rajzol, ha változott valami; elhagyáskor elengedi a WebGL-t.
 */
import { useEffect, useRef, useState } from "react";
import { FURNITURE_CLOTH, FURNITURE_MODELS, FURNITURE_PALETTE, type ModelKind } from "@/assets/furniture";
import {
  FURNITURE,
  furnitureBase,
  furnitureParts,
  furnitureSize,
  ROOM_COLORS,
  SEAT_DEPTH,
  type FurnitureKind,
  type PlacedFurniture,
  type RoomColor,
  type RoomMaterial,
} from "@/dsp/roomFurnish";
import { useReducedMotion } from "@/analog/useAnalogFeed";
import { treatable, type AbsorbSpot } from "@/dsp/roomAbsorb";
import type { SoundPath } from "@/dsp/roomPaths";
import type { RayScene, Treatment } from "@/dsp/roomRays";
import { ceilingOf, insidePlan, planOutline, shapeBounds, wallPoints, type RoomShape } from "@/dsp/roomShape";
import type { RoomPlace, RoomPoint } from "@/dsp/roomModes";
import { loadLocalThree } from "@/dsp/threeLoader";
import { useAppStore } from "@/store/appStore";
import { createRoomFx, type RoomFx } from "@/views/measure/roomFx";
import { PLACE_LABEL_KEY } from "@/views/measure/RoomPlanDrawing";
import { useRoomShapeStore, type RoomColors } from "@/views/measure/roomShapeStore";
import type { T } from "@/views/measure/useMeasureModel";

/* eslint-disable @typescript-eslint/no-explicit-any */
type Any = any;

type RoomPoint2 = { x: number; y: number };

interface Camera {
  yaw: number;
  pitch: number;
  zoom: number;
}
const HOME: Camera = { yaw: 0.55, pitch: 0.62, zoom: 1 };

/**
 * Merre forduljon a kamera, hogy a lap szobába néző oldala látszódjon: a legközelebbi olyan irány, ahonnan már szemből
 * látszik. `null`, ha most is jól látszik, vagy a lap vízszintes.
 */
export function turnToFace(yaw: number, n: readonly [number, number, number]): number | null {
  const flat = Math.hypot(n[0], n[1]);
  if (flat < 0.5 || (Math.sin(yaw) * n[0] + Math.cos(yaw) * n[1]) / flat > 0.35) return null;
  const front = Math.atan2(n[0], n[1]);
  const away = Math.atan2(Math.sin(yaw - front), Math.cos(yaw - front));
  return yaw - away + Math.sign(away || 1) * 0.65;
}

/** Futás közben megőrzött nézet: fül- és módváltás után ugyanoda tér vissza. */
let kept: Camera = HOME;

function decode(kind: ModelKind) {
  const m = FURNITURE_MODELS[kind];
  const bytes = (s: string) => Uint8Array.from(atob(s), (c) => c.charCodeAt(0));
  const raw = bytes(m.data);
  const view = new DataView(raw.buffer);
  const pos = new Float32Array(m.verts * 3);
  const normal = new Float32Array(m.verts * 3);
  const tint = new Uint8Array(m.verts);
  for (let i = 0; i < m.verts; i++) {
    for (let a = 0; a < 3; a++) {
      // 0..1 a befoglaló dobozban; a padlón áll, vízszintesen középen
      const v = (view.getInt16(i * 10 + a * 2, true) + 32768) / 65535;
      pos[i * 3 + a] = a === 1 ? v : v - 0.5;
      normal[i * 3 + a] = view.getInt8(i * 10 + 6 + a) / 127;
    }
    tint[i] = raw[i * 10 + 9]!;
  }
  const ix = bytes(m.index);
  return { pos, normal, tint, index: new Uint16Array(ix.buffer, 0, ix.length / 2) };
}

const hasModel = (k: FurnitureKind): k is ModelKind => k in FURNITURE_MODELS;

/** Az „Elnyelés” nézet rétege: a visszavert hang foltjai, a hang útjai, a próbapanelek és a számozott helyek. */
export interface HeatLayer {
  /** A panelek nélküli szoba lapjai. */
  scene: RayScene;
  /** A foltok 0–1 erőssége (`glowLevels`): a mostani, és ha van próbapanel, a nélküle számolt. */
  now: Float32Array;
  before: Float32Array | null;
  paths: readonly SoundPath[];
  panels: readonly Treatment[];
  spots: readonly AbsorbSpot[];
  chosen: number;
  onChoose: (index: number) => void;
  playing: boolean;
  /** 0: panelek nélkül, 1: panelekkel. */
  compare: number;
}

interface Scene3d {
  heat(layer: HeatLayer | null): void;
  /** Csökkentett mozgás és láthatóság. */
  motion(calm: boolean, seen: boolean): void;
  sync(shape: RoomShape, places: Record<RoomPlace, RoomPoint>, furniture: readonly PlacedFurniture[], wall: number, thing: number | null, paint: { colors: RoomColors; floor: RoomMaterial }): void;
  look(c: Camera): void;
  dispose(): void;
  /** Mit fogott meg az egér, és hol a padlón. */
  pick(x: number, y: number): { place?: RoomPlace; thing?: number } | null;
  floorAt(x: number, y: number): { x: number; y: number } | null;
  labelAt(p: RoomPoint): { x: number; y: number };
}

function createScene(THREE: Any, canvas: HTMLCanvasElement, colors: Record<"bg" | "line" | "accent", string | number>, light: boolean): Scene3d {
  const renderer = new THREE.WebGLRenderer({ canvas, antialias: true });
  renderer.outputEncoding = THREE.sRGBEncoding;
  renderer.shadowMap.enabled = true;
  renderer.shadowMap.type = THREE.PCFSoftShadowMap;
  // Az árnyék csak akkor számolódik újra, ha a szoba vagy egy panel mozdul
  renderer.shadowMap.autoUpdate = false;
  const scene = new THREE.Scene();
  const linear = (c: string | number) => new THREE.Color(c).convertSRGBToLinear();
  scene.background = new THREE.Color(colors.bg); // a háttér nem megy át a színtér-átalakításon
  const camera = new THREE.PerspectiveCamera(30, 1, 0.1, 120);
  const sky = new THREE.HemisphereLight(0xf4f1ec, 0x5a524a, 0.72);
  scene.add(sky);
  const sun = new THREE.DirectionalLight(0xfff4e4, 0.85);
  sun.castShadow = true;
  sun.shadow.mapSize.set(2048, 2048);
  sun.shadow.bias = -0.0006;
  scene.add(sun, sun.target);

  const world = new THREE.Group();
  scene.add(world);
  let fx: RoomFx | null = null;
  let layer: HeatLayer | null = null;
  let calm = false;
  let seen = true;
  let raf = 0;
  let last = 0;
  const kill: Array<{ dispose(): void }> = [];
  const keep = <M extends { dispose(): void }>(m: M): M => (kill.push(m), m);
  const cache = new Map<string, Any>();
  const mat = (color: string | number, extra: object = {}) => keep(new THREE.MeshStandardMaterial({ color: linear(color), roughness: 0.92, ...extra }));
  const M = {
    glass: mat(0x9b9187, { side: THREE.DoubleSide, transparent: true, opacity: 0.12, depthWrite: false }),
    pick: keep(new THREE.MeshBasicMaterial({ color: linear(colors.accent), side: THREE.DoubleSide, transparent: true, opacity: 0.09, depthWrite: false })),
    slope: keep(new THREE.MeshBasicMaterial({ color: linear(colors.accent), side: THREE.DoubleSide, transparent: true, opacity: 0.14, depthWrite: false })),
    line: keep(new THREE.LineBasicMaterial({ color: linear(colors.line), transparent: true, opacity: 0.75 })),
    accent: keep(new THREE.LineBasicMaterial({ color: linear(colors.accent) })),
    model: keep(new THREE.MeshStandardMaterial({ vertexColors: true, roughness: 0.92 })),
    dark: mat(0x1f1b19, { roughness: 0.6 }),
    box: mat(0x3b2f27),
    cone: mat(0xb8aca0, { roughness: 0.4 }),
    metal: mat(0xa8a49d, { roughness: 0.35 }),
    pane: keep(new THREE.MeshBasicMaterial({ color: linear(0x9fc4de), side: THREE.DoubleSide, transparent: true, opacity: 0.55, depthWrite: false })),
    frame: mat(0xe9e4da),
    screen: mat(0x121416, { roughness: 0.25 }),
    vase: mat(0x8a6a52),
    ear: keep(new THREE.MeshStandardMaterial({ color: linear(colors.accent), roughness: 0.6 })),
  };
  const books = [0x8c5a3c, 0x6f7f78, 0xb89b6a, 0x54606e, 0xa8907a, 0x7a4a3a].map((c) => mat(c));
  let geos: Array<{ dispose(): void }> = [];
  const geo = <G extends { dispose(): void }>(g: G): G => (geos.push(g), g);
  let bounds = { x0: 0, y0: 0, x1: 4, y1: 5 };
  let ground: readonly RoomPoint2[] = [];
  let height = 2.6;
  let cam = kept;
  let walls: Array<{ solid: Any; clear: Any; nx: number; ny: number; mx: number; my: number }> = [];

  const mesh = (g: Any, m: Any, shadow = true) => {
    const o = new THREE.Mesh(g, m);
    o.castShadow = shadow;
    o.receiveShadow = true;
    return o;
  };
  const box = (parent: Any, w: number, h: number, d: number, x: number, y: number, z: number, m: Any) => {
    const o = mesh(geo(new THREE.BoxGeometry(w, h, d)), m);
    o.position.set(x, y, z);
    parent.add(o);
    return o;
  };
  const line = (points: number[][], m: Any) => {
    const g = geo(new THREE.BufferGeometry());
    g.setAttribute("position", new THREE.Float32BufferAttribute(points.flat(), 3));
    return new THREE.Line(g, m);
  };

  /** Azonos színű anyag csak egyszer készül. */
  const paints = new Map<string, Any>();
  const paint = (color: number, shade = 1, side = false): Any => {
    const key = `${color}|${shade}|${side}`;
    let m = paints.get(key);
    if (!m) {
      m = mat(color, side ? { side: THREE.DoubleSide } : {});
      m.color.multiplyScalar(shade);
      paints.set(key, m);
    }
    return m;
  };
  /** Padlómintázat: 2 × 2 méteres, ismétlődő rajz. */
  const floors = new Map<string, Any>();
  const floorOf = (material: RoomMaterial, color: number): Any => {
    const key = `${material}|${color}`;
    let m = floors.get(key);
    if (m) return m;
    m = mat(color);
    const cv = document.createElement("canvas");
    cv.width = cv.height = 512;
    const c = cv.getContext("2d");
    if (c && !material.startsWith("carpet")) {
      const [cols, rows] = material === "tile" ? [6, 6] : material === "planks" ? [8, 32] : [2, 12];
      const w = 512 / cols;
      const h = 512 / rows;
      for (let y = 0; y < rows; y++) {
        for (let x = -1; x < cols; x++) {
          // Kis tónuskülönbség deszkánként, állandó mintával
          const tone = 176 + ((((y * 73 + x * 151) % 79) + 79) % 79);
          c.fillStyle = `rgb(${tone},${tone},${tone})`;
          c.fillRect((x + (material === "tile" ? 0 : ((y * 5) % 8) / 8)) * w, y * h, w, h);
          c.strokeStyle = "rgba(0,0,0,0.45)";
          c.strokeRect((x + (material === "tile" ? 0 : ((y * 5) % 8) / 8)) * w, y * h, w, h);
        }
      }
      const map = keep(new THREE.CanvasTexture(cv));
      map.wrapS = map.wrapT = THREE.RepeatWrapping;
      map.repeat.set(0.5, 0.5);
      map.anisotropy = 8;
      m.map = map;
    }
    floors.set(key, m);
    return m;
  };
  /** Lekerekített doboz (párna, kárpit). */
  const soft = (parent: Any, w: number, h: number, d: number, x: number, y: number, z: number, m: Any, round = 0.05) => {
    const q = Math.min(round, w / 2 - 0.005, h / 2 - 0.005, d / 2 - 0.005);
    const [a, b] = [w / 2 - q, h / 2 - q];
    const s = new THREE.Shape([new THREE.Vector2(-a, -b), new THREE.Vector2(a, -b), new THREE.Vector2(a, b), new THREE.Vector2(-a, b)]);
    const g = geo(new THREE.ExtrudeGeometry(s, { depth: d - 2 * q, bevelEnabled: true, bevelThickness: q, bevelSize: q, bevelSegments: 4 }));
    g.translate(0, 0, -(d / 2 - q));
    const o = mesh(g, m);
    o.position.set(x, y, z);
    parent.add(o);
    return o;
  };
  const rod = (parent: Any, r1: number, r2: number, h: number, x: number, y: number, z: number, m: Any) => {
    const o = mesh(geo(new THREE.CylinderGeometry(r1, r2, h, 20)), m);
    o.position.set(x, y, z);
    parent.add(o);
    return o;
  };

  const model = (kind: ModelKind, color: number) => {
    const key = `${kind}|${color}`;
    let g = cache.get(key);
    if (!g) {
      const d = decode(kind);
      g = keep(new THREE.BufferGeometry());
      const c = new Float32Array(d.pos.length);
      // A kárpit a választott színt kapja, a világosabb és sötétebb részek aránya megmarad
      const shades = FURNITURE_PALETTE.map((h, i) => (FURNITURE_CLOTH[i] === undefined ? linear(h) : linear(color).multiplyScalar(FURNITURE_CLOTH[i])));
      d.tint.forEach((t, i) => shades[t].toArray(c, i * 3));
      g.setAttribute("position", new THREE.BufferAttribute(d.pos, 3));
      g.setAttribute("normal", new THREE.BufferAttribute(d.normal, 3));
      g.setAttribute("color", new THREE.BufferAttribute(c, 3));
      g.setIndex(new THREE.BufferAttribute(d.index, 1));
      cache.set(key, g);
    }
    return g;
  };

  /** Ülő- és hátpárnák egy egyenes szakaszra, `n` darab. */
  const cushions = (parent: Any, x0: number, x1: number, z: number, m: Any, along: "x" | "z") => {
    const n = Math.max(1, Math.round((x1 - x0) / 0.7));
    const s = (x1 - x0) / n;
    for (let i = 0; i < n; i++) {
      const at = x0 + (i + 0.5) * s;
      if (along === "x") {
        soft(parent, s - 0.015, 0.17, SEAT_DEPTH - 0.26, at, 0.43, z + 0.11, m, 0.06);
        soft(parent, s - 0.03, 0.4, 0.18, at, 0.66, z - 0.2, m, 0.08).rotation.x = -0.16;
      } else {
        soft(parent, SEAT_DEPTH - 0.26, 0.17, s - 0.015, z + 0.11, 0.43, at, m, 0.06);
        soft(parent, 0.18, 0.4, s - 0.03, z - 0.2, 0.66, at, m, 0.08).rotation.z = 0.16;
      }
    }
  };

  const things: Partial<Record<FurnitureKind, (g: Any, w: number, d: number, h: number, color: number) => void>> = {
    rug: (g, w, d, _h, color) => {
      box(g, w, 0.012, d, 0, 0.007, 0, paint(color, 0.55));
      box(g, w - 0.14, 0.014, d - 0.14, 0, 0.008, 0, paint(color, 0.85));
    },
    curtain: (g, w, d, h, color) => {
      const n = Math.max(3, Math.round(w / 0.09));
      const c = geo(new THREE.CylinderGeometry(d / 2.2, d / 2.2, h - 0.06, 10));
      for (let i = 0; i < n; i++) {
        const o = mesh(c, paint(color));
        o.position.set(-w / 2 + ((i + 0.5) * w) / n, h / 2, 0);
        g.add(o);
      }
      box(g, w + 0.16, 0.03, 0.03, 0, h, 0, M.dark);
    },
    panel: (g, w, d, h, color) => void soft(g, w, h, d, 0, h / 2, 0, paint(color), 0.015),
    cornerSofa: (g, w, d, h, color) => {
      const m = paint(color);
      const low = paint(color, 0.72);
      const S = SEAT_DEPTH;
      const [x0, z0] = [-w / 2, -d / 2];
      soft(g, w, 0.32, S, 0, 0.2, z0 + S / 2, low);
      soft(g, S, 0.32, d - S + 0.1, x0 + S / 2, 0.2, z0 + S + (d - S) / 2 - 0.05, low);
      soft(g, w, h - 0.12, 0.22, 0, h / 2 + 0.03, z0 + 0.11, m, 0.08);
      soft(g, 0.22, h - 0.12, d, x0 + 0.11, h / 2 + 0.03, 0, m, 0.08);
      soft(g, 0.22, 0.56, S - 0.04, w / 2 - 0.11, 0.33, z0 + S / 2, m, 0.09);
      soft(g, S - 0.04, 0.56, 0.22, x0 + S / 2, 0.33, d / 2 - 0.11, m, 0.09);
      cushions(g, x0 + S - 0.05, w / 2 - 0.23, z0 + S / 2, m, "x");
      cushions(g, z0 + S - 0.05, d / 2 - 0.23, x0 + S / 2, m, "z");
      soft(g, S - 0.3, 0.17, S - 0.3, x0 + S / 2 + 0.08, 0.43, z0 + S / 2 + 0.08, m, 0.06);
    },
    officeChair: (g, w, d, h, color) => {
      const m = paint(color);
      for (let i = 0; i < 5; i++) {
        const leg = box(g, 0.05, 0.035, d * 0.46, 0, 0.09, 0, M.dark);
        leg.geometry.translate(0, 0, d * 0.23);
        leg.rotation.y = (i * 2 * Math.PI) / 5;
        const a = (i * 2 * Math.PI) / 5;
        rod(g, 0.03, 0.03, 0.05, Math.sin(a) * d * 0.46, 0.035, Math.cos(a) * d * 0.46, M.dark);
      }
      rod(g, 0.03, 0.03, 0.34, 0, 0.27, 0, M.metal);
      soft(g, w * 0.78, 0.1, d * 0.76, 0, 0.48, 0, m, 0.04);
      soft(g, w * 0.72, h - 0.58, 0.09, 0, 0.55 + (h - 0.58) / 2, -d * 0.36, m, 0.04).rotation.x = -0.1;
      for (const s of [-1, 1]) soft(g, 0.06, 0.04, d * 0.45, s * w * 0.44, 0.7, 0, M.dark, 0.015);
    },
    table: (g, w, d, h, color) => {
      const m = paint(color);
      soft(g, w, 0.045, d, 0, h - 0.022, 0, m, 0.012);
      box(g, w - 0.1, 0.06, d - 0.1, 0, h - 0.07, 0, paint(color, 0.8));
      for (const a of [-1, 1]) for (const b of [-1, 1]) box(g, 0.05, h - 0.04, 0.05, a * (w / 2 - 0.05), (h - 0.04) / 2, b * (d / 2 - 0.05), m);
    },
    desk: (g, w, d, h, color) => {
      const m = paint(color);
      box(g, w, 0.03, d, 0, h - 0.015, 0, m);
      for (const s of [-1, 1]) box(g, 0.03, h - 0.03, d * 0.9, s * (w / 2 - 0.03), (h - 0.03) / 2, 0, paint(color, 0.8));
      box(g, w - 0.08, 0.3, 0.02, 0, h - 0.2, -d * 0.36, paint(color, 0.7));
      box(g, 0.56, 0.33, 0.025, 0, h + 0.26, -d * 0.18, M.screen);
      box(g, 0.05, 0.1, 0.04, 0, h + 0.05, -d * 0.2, M.dark);
      box(g, 0.22, 0.012, 0.14, 0, h + 0.006, -d * 0.18, M.dark);
      box(g, 0.42, 0.018, 0.13, 0, h + 0.009, d * 0.18, M.dark);
    },
    dresser: (g, w, d, h, color) => {
      box(g, w, h, d - 0.02, 0, h / 2, -0.01, paint(color, 0.75));
      box(g, w + 0.03, 0.025, d + 0.02, 0, h, 0, paint(color));
      const rows = Math.max(2, Math.round(h / 0.2));
      const s = (h - 0.08) / rows;
      for (let i = 0; i < rows; i++) {
        box(g, w - 0.04, s - 0.015, 0.02, 0, 0.05 + (i + 0.5) * s, d / 2 - 0.01, paint(color));
        for (const q of w > 0.7 ? [-w / 4, w / 4] : [0]) box(g, 0.1, 0.012, 0.02, q, 0.05 + (i + 0.55) * s, d / 2 + 0.01, M.metal);
      }
    },
    wardrobe: (g, w, d, h, color) => {
      box(g, w, h, d, 0, h / 2, 0, paint(color));
      const n = Math.max(2, Math.round(w / 0.6));
      for (let i = 1; i < n; i++) box(g, 0.012, h - 0.08, 0.01, -w / 2 + (i * w) / n, h / 2, d / 2 + 0.002, M.dark);
    },
    wallUnit: (g, w, d, h, color) => {
      const m = paint(color);
      const back = paint(color, 0.6);
      const side = Math.min(0.55, w / 5);
      box(g, w, 0.42, d, 0, 0.21, 0, back);
      const doors = Math.max(2, Math.round(w / 0.6));
      for (let i = 0; i < doors; i++) box(g, w / doors - 0.015, 0.34, 0.02, -w / 2 + ((i + 0.5) * w) / doors, 0.22, d / 2, m);
      box(g, w + 0.02, 0.025, d + 0.02, 0, 0.43, 0, m);
      for (const s of [-1, 1]) {
        const x = s * (w / 2 - side / 2);
        box(g, side, h - 0.44, d * 0.8, x, 0.44 + (h - 0.44) / 2, -d * 0.1, back);
        // Üvegajtó fa kerettel
        const z = d * 0.3 + 0.012;
        box(g, side - 0.1, h - 0.6, 0.008, x, 0.44 + (h - 0.44) / 2, z, M.pane);
        for (const q of [-1, 1]) box(g, 0.05, h - 0.46, 0.022, x + q * (side / 2 - 0.03), 0.44 + (h - 0.44) / 2, z, m);
        for (const y of [0.47, h - 0.03]) box(g, side, 0.06, 0.022, x, y, z, m);
        box(g, side + 0.03, 0.03, d * 0.86, x, h, -d * 0.1, m);
      }
      const mid = w - 2 * side;
      box(g, mid, h - 0.44, 0.015, 0, 0.44 + (h - 0.44) / 2, -d / 2 + 0.01, paint(color, 0.45));
      box(g, mid, 0.03, d * 0.6, 0, h - 0.32, -d * 0.18, m);
      box(g, mid, 0.03, d * 0.6, 0, h - 0.02, -d * 0.18, m);
      const tv = Math.min(mid - 0.12, 1.25);
      if (tv > 0.5) {
        box(g, tv, tv * 0.57, 0.04, 0, 0.5 + tv * 0.285, 0, M.screen);
        box(g, tv * 0.4, 0.02, 0.2, 0, 0.455, 0, M.dark);
      }
    },
    plant: (g, w, _d, h) => {
      rod(g, 0.16, 0.12, 0.3, 0, 0.15, 0, M.vase);
      const green = paint(ROOM_COLORS.green);
      const n = Math.max(3, Math.round((h - 0.3) / 0.28));
      for (let i = 0; i < n; i++) {
        const q = (1 - i / (n + 0.6)) * w * 0.5;
        const o = mesh(geo(new THREE.ConeGeometry(q, ((h - 0.3) / n) * 1.6, 9)), green);
        o.position.y = 0.3 + ((i + 0.65) * (h - 0.3)) / n;
        o.rotation.y = i * 0.7;
        g.add(o);
      }
    },
    shelf: (g, w, d, h, color) => {
      const m = paint(color);
      box(g, w, h, 0.02, 0, h / 2, -d / 2 + 0.01, paint(color, 0.7));
      for (const s of [-1, 1]) box(g, 0.03, h, d, (s * (w - 0.03)) / 2, h / 2, 0, m);
      const rows = Math.max(2, Math.round(h / 0.37));
      for (let q = 0; q <= rows; q++) box(g, w, 0.025, d, 0, 0.0125 + (q * (h - 0.025)) / rows, 0, m);
      for (let q = 0; q < rows; q++) {
        let x = -w / 2 + 0.04;
        for (let k = q * 7; x < w / 2 - 0.12; k++) {
          const bw = 0.03 + ((k * 37) % 5) * 0.008;
          const bh = Math.min(h / rows - 0.05, 0.2 + ((k * 53) % 7) * 0.016);
          box(g, bw, bh, d * 0.66, x + bw / 2, 0.03 + (q * (h - 0.025)) / rows + bh / 2, 0.02, books[(k * 31) % 6]);
          x += bw + 0.004;
        }
      }
    },
  };

  const thing = (f: PlacedFurniture): Any => {
    const [w, d, h] = furnitureSize(f);
    const color = ROOM_COLORS[f.color ?? FURNITURE[f.kind].color];
    const g = new THREE.Group();
    const own = things[f.kind];
    if (own) own(g, w, d, h, color);
    else if (hasModel(f.kind)) {
      const o = mesh(model(f.kind, color), M.model);
      o.scale.set(w, h, d);
      g.add(o);
    }
    g.position.set(f.x, furnitureBase(f), f.y);
    g.rotation.y = (-f.turn * Math.PI) / 180;
    return g;
  };

  const speaker = (p: RoomPoint, to: RoomPoint, stand: number, color: RoomColor | null) => {
    const g = new THREE.Group();
    // A p a mélysugárzó közepe. Bútoron álló hangfal kicsi, a padlón álló magas
    const top = p.z + 0.24;
    const small = stand > 0;
    const h = small ? Math.min(0.4, top - stand) : Math.min(1.1, top);
    const body = color ? paint(ROOM_COLORS[color]) : M.box;
    const [w, d] = small ? [0.2, 0.24] : [0.22, 0.28];
    soft(g, w, h, d, 0, top - h / 2, 0, body, 0.012);
    if (top - h - stand > 0.02) box(g, 0.06, top - h - stand, 0.06, 0, stand + (top - h - stand) / 2, 0, M.dark);
    for (const [y, r] of [
      [p.z + 0.14, 0.032],
      [p.z, 0.068],
    ] as const) {
      for (const [q, m, z] of [
        [r + 0.012, M.dark, 0.004],
        [r * 0.72, M.cone, 0.009],
      ] as const) {
        const c = mesh(geo(new THREE.CylinderGeometry(q, q, 0.012, 28)), m);
        c.rotation.x = Math.PI / 2;
        c.position.set(0, y, d / 2 + z);
        g.add(c);
      }
    }
    g.position.set(p.x, 0, p.y);
    g.rotation.y = Math.atan2(to.x - p.x, to.y - p.y);
    return g;
  };
  /** A hangfal alatti bútor teteje, ha tényleg alatta van. */
  const standOf = (p: RoomPoint, furniture: readonly PlacedFurniture[]): number => {
    let top = 0;
    for (const f of furniture) {
      if (FURNITURE[f.kind].wall !== undefined || f.kind === "rug") continue;
      const t = (f.turn * Math.PI) / 180;
      const [rx, ry] = [p.x - f.x, p.y - f.y];
      const [lx, ly] = [rx * Math.cos(t) + ry * Math.sin(t), -rx * Math.sin(t) + ry * Math.cos(t)];
      const h = furnitureSize(f)[2];
      if (h > 0.3 && h < p.z && furnitureParts(f).some((q) => Math.abs(lx - q.x) <= q.w / 2 && Math.abs(ly - q.y) <= q.d / 2)) top = Math.max(top, h);
    }
    return top;
  };

  const place = () => {
    const w = canvas.clientWidth || 640;
    const h = canvas.clientHeight || 400;
    if (canvas.width !== Math.round(w * renderer.getPixelRatio()) || canvas.height !== Math.round(h * renderer.getPixelRatio())) {
      renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 2));
      renderer.setSize(w, h, false);
    }
    const cx = (bounds.x0 + bounds.x1) / 2;
    const cz = (bounds.y0 + bounds.y1) / 2;
    const size = Math.hypot(bounds.x1 - bounds.x0, bounds.y1 - bounds.y0, height);
    camera.aspect = w / h;
    const half = Math.tan((camera.fov * Math.PI) / 360) * Math.min(1, camera.aspect);
    const dist = (size * 0.5) / half / cam.zoom;
    const t = { x: cx, y: height * 0.24, z: cz };
    camera.position.set(
      t.x + dist * Math.sin(cam.yaw) * Math.cos(cam.pitch),
      t.y + dist * Math.sin(cam.pitch),
      t.z + dist * Math.cos(cam.yaw) * Math.cos(cam.pitch)
    );
    camera.lookAt(t.x, t.y, t.z);
    camera.updateProjectionMatrix();
    camera.updateMatrixWorld();
    for (const q of walls) {
      // Ami a kamera és a szoba között áll, az átlátszó
      const facing = (camera.position.x - q.mx) * q.nx + (camera.position.z - q.my) * q.ny > 0;
      q.solid.visible = facing;
      q.clear.visible = !facing;
    }
    fx?.facing(camera);
    renderer.render(scene, camera);
  };
  /** Csak addig rajzol folyamatosan, amíg van mit mozgatni, és a rajz látszik. */
  const wake = () => {
    if (raf || !fx || !seen) return;
    last = 0;
    const step = (now: number) => {
      raf = 0;
      if (!fx || !seen) return;
      const { more, solid } = fx.tick(last ? Math.min(0.1, (now - last) / 1000) : 0);
      last = now;
      if (solid) renderer.shadowMap.needsUpdate = true;
      renderer.render(scene, camera);
      if (more) raf = requestAnimationFrame(step);
    };
    raf = requestAnimationFrame(step);
  };

  const ray = new THREE.Raycaster();
  const aim = (x: number, y: number) => {
    const r = canvas.getBoundingClientRect();
    ray.setFromCamera(new THREE.Vector2(((x - r.left) / r.width) * 2 - 1, 1 - ((y - r.top) / r.height) * 2), camera);
  };
  let grips: Any[] = [];

  return {
    sync(shape, places, furniture, wall, selected, { colors: tint, floor: floorMaterial }) {
      const wallPaint = paint(tint.wall ? ROOM_COLORS[tint.wall] : 0x7b736b, 1, true);
      world.clear();
      for (const g of geos) g.dispose();
      geos = [];
      grips = [];
      walls = [];
      const outline = planOutline(shape);
      bounds = shapeBounds(outline);
      ground = outline;
      height = shape.height;
      const c = shape.corners;
      const n = c.length;
      const top = ceilingOf(shape);
      let area = 0;
      for (let i = 0; i < n; i++) area += c[i]!.x * c[(i + 1) % n]!.y - c[(i + 1) % n]!.x * c[i]!.y;
      const turn = Math.sign(area) || 1;

      const plan = new THREE.Shape(outline.map((p) => new THREE.Vector2(p.x, -p.y)));
      const floor = mesh(geo(new THREE.ExtrudeGeometry(plan, { depth: 0.08, bevelEnabled: false })), floorOf(floorMaterial, tint.floor ? ROOM_COLORS[tint.floor] : 0x7d6c5b), false);
      floor.rotation.x = -Math.PI / 2;
      floor.position.y = -0.08;
      world.add(floor);

      c.forEach((_, i) => {
        const pts = wallPoints(shape, i);
        const crest: number[][] = [];
        for (let q = 0; q < pts.length - 1; q++) {
          const a = pts[q]!;
          const b = pts[q + 1]!;
          const len = Math.hypot(b.x - a.x, b.y - a.y);
          const nx = (-(b.y - a.y) / len) * turn;
          const ny = ((b.x - a.x) / len) * turn;
          // A fal felső éle követi a ferde mennyezetet
          const holes = pts.length === 2 ? (shape.openings ?? []).filter((o) => o.wall === i) : [];
          const steps = shape.slopes.length > 0 ? Math.max(1, Math.ceil(len / 0.1)) : 1;
          const cuts = [...Array.from({ length: steps + 1 }, (_, s) => s / steps), ...holes.flatMap((o) => [o.start / len, (o.start + o.width) / len])]
            .map((s) => Math.min(1, s))
            .sort((p, r) => p - r)
            .filter((s, k, all) => k === 0 || s - all[k - 1]! > 1e-5);
          const edge = cuts.map((s) => {
            const u = Math.min(1 - 1e-4, Math.max(1e-4, s));
            return [a.x + (b.x - a.x) * s, top(a.x + (b.x - a.x) * u + nx * 1e-3, a.y + (b.y - a.y) * u + ny * 1e-3), a.y + (b.y - a.y) * s];
          });
          const strip: number[] = [];
          for (let s = 0; s < edge.length - 1; s++) {
            const [p, r] = [edge[s]!, edge[s + 1]!];
            const mid = ((cuts[s]! + cuts[s + 1]!) / 2) * len;
            const o = holes.find((q) => mid > q.start && mid < q.start + q.width);
            // A nyílás alatt és fölött megmarad a fal
            const spans = o ? [[0, o.sill, 0, o.sill], [o.sill + o.height, p[1]!, o.sill + o.height, r[1]!]] : [[0, p[1]!, 0, r[1]!]];
            for (const [p0, p1, r0, r1] of spans as [number, number, number, number][]) {
              if (p1 - p0 < 1e-4 && r1 - r0 < 1e-4) continue;
              strip.push(p[0]!, p0, p[2]!, r[0]!, r0, r[2]!, r[0]!, r1, r[2]!, p[0]!, p0, p[2]!, r[0]!, r1, r[2]!, p[0]!, p1, p[2]!);
            }
          }
          for (const o of holes) {
            const at = (s: number, h: number) => [a.x + ((b.x - a.x) * s) / len + nx * 0.004, h, a.y + ((b.y - a.y) * s) / len + ny * 0.004];
            const [s0, s1, h0, h1] = [o.start, o.start + o.width, o.sill, o.sill + o.height];
            const f = new THREE.Group();
            const jamb = (s: number, h: number, w: number, k: number) => {
              const q = box(f, w, k, 0.06, 0, 0, 0, M.frame);
              q.position.set(...(at(s, h) as [number, number, number]));
              q.rotation.y = -Math.atan2(b.y - a.y, b.x - a.x);
            };
            jamb(s0, (h0 + h1) / 2, 0.05, h1 - h0);
            jamb(s1, (h0 + h1) / 2, 0.05, h1 - h0);
            jamb((s0 + s1) / 2, h1, o.width + 0.05, 0.05);
            if (o.window) {
              jamb((s0 + s1) / 2, h0, o.width + 0.05, 0.05);
              const parts = Math.max(1, Math.round(o.width / 0.8));
              for (let q = 1; q < parts; q++) jamb(s0 + (q * o.width) / parts, (h0 + h1) / 2, 0.035, h1 - h0);
              const pane = mesh(geo(new THREE.PlaneGeometry(o.width, o.height)), M.pane, false);
              pane.position.set(...(at((s0 + s1) / 2, (h0 + h1) / 2) as [number, number, number]));
              pane.rotation.y = -Math.atan2(b.y - a.y, b.x - a.x);
              f.add(pane);
            }
            world.add(f);
          }
          const g = geo(new THREE.BufferGeometry());
          g.setAttribute("position", new THREE.Float32BufferAttribute(strip, 3));
          g.computeVertexNormals();
          const solid = mesh(g, wallPaint, false);
          const clear = mesh(g, M.glass, false);
          world.add(solid, clear);
          if (i === wall) world.add(mesh(g, M.pick, false));
          walls.push({ solid, clear, nx, ny, mx: (a.x + b.x) / 2, my: (a.y + b.y) / 2 });
          crest.push(...edge);
        }
        const a = pts[0]!;
        world.add(line(crest, M.line), line([[a.x, 0, a.y], crest[0]!], M.line), line(pts.map((p) => [p.x, 0.002, p.y]), M.line));
      });

      // Ferde síkok: finom rácson, csak a szobán belül
      if (shape.slopes.length > 0) {
        const step = 0.1;
        const v: number[] = [];
        for (const s of shape.slopes) {
          const a = c[s.wall]!;
          const b = c[(s.wall + 1) % n]!;
          const len = Math.hypot(b.x - a.x, b.y - a.y);
          const ux = (b.x - a.x) / len;
          const uy = (b.y - a.y) / len;
          const nx = -uy * turn;
          const ny = ux * turn;
          const nu = Math.max(1, Math.round((len + 2 * s.width) / step));
          const nw = Math.max(1, Math.round(s.width / step));
          // Kifelé ívelt falnál az ívig ér a vízszintes, alacsony rész
          const back = shape.arcs?.some((o) => o.wall === s.wall && o.out) ? Math.ceil(len / 2 / (s.width / nw)) : 0;
          const plane = (o: number) => s.low + (Math.max(0, o) / s.width) * (shape.height - s.low);
          for (let j = -back; j < nw; j++) {
            for (let i = 0; i < nu; i++) {
              const uAt = (q: number) => -s.width + (q * (len + 2 * s.width)) / nu;
              const oAt = (q: number) => (q * s.width) / nw;
              const mx = a.x + ux * uAt(i + 0.5) + nx * oAt(j + 0.5);
              const my = a.y + uy * uAt(i + 0.5) + ny * oAt(j + 0.5);
              if (!insidePlan(outline, mx, my) || Math.abs(top(mx, my) - plane(oAt(j + 0.5))) > 0.02) continue;
              const pt = (iu: number, jo: number) => [a.x + ux * uAt(iu) + nx * oAt(jo), plane(oAt(jo)), a.y + uy * uAt(iu) + ny * oAt(jo)];
              v.push(...pt(i, j), ...pt(i + 1, j), ...pt(i + 1, j + 1), ...pt(i, j), ...pt(i + 1, j + 1), ...pt(i, j + 1));
            }
          }
          world.add(line([[a.x, s.low, a.y], [b.x, s.low, b.y]], M.accent));
        }
        const g = geo(new THREE.BufferGeometry());
        g.setAttribute("position", new THREE.Float32BufferAttribute(v, 3));
        world.add(mesh(g, M.slope, false));
      }

      furniture.forEach((f, i) => {
        const o = thing(f);
        o.userData = { thing: i };
        world.add(o);
        grips.push(o);
        if (i === selected) {
          const [w, d] = furnitureSize(f);
          const lift = furnitureBase(f) + 0.03;
          const q = [[-w / 2, -d / 2], [w / 2, -d / 2], [w / 2, d / 2], [-w / 2, d / 2], [-w / 2, -d / 2]].map(([x, z]) => [x! * 1.04, lift, z! * 1.04]);
          const ring = line(q, M.accent);
          ring.position.set(o.position.x, 0, o.position.z);
          ring.rotation.copy(o.rotation);
          world.add(ring);
        }
      });
      for (const p of ["left", "right"] as const) {
        const o = speaker(places[p], places.listener, standOf(places[p], furniture), tint.speaker);
        o.userData = { place: p };
        world.add(o);
        grips.push(o);
      }
      const ear = mesh(geo(new THREE.SphereGeometry(0.1, 20, 14)), M.ear);
      ear.position.set(places.listener.x, places.listener.z, places.listener.y);
      ear.userData = { place: "listener" };
      world.add(ear);
      grips.push(ear);

      const span = Math.max(bounds.x1 - bounds.x0, bounds.y1 - bounds.y0) / 2 + 1.5;
      const cx = (bounds.x0 + bounds.x1) / 2;
      const cz = (bounds.y0 + bounds.y1) / 2;
      sun.position.set(cx - 3.5, 8, cz + 5);
      sun.target.position.set(cx, 0, cz);
      Object.assign(sun.shadow.camera, { left: -span, right: span, top: span, bottom: -span, far: 25 });
      sun.shadow.camera.updateProjectionMatrix();
      renderer.shadowMap.needsUpdate = true;
      place();
    },
    heat(next) {
      const old = layer;
      layer = next;
      // A foltok nézetében a szoba sötétebb, hogy a színek látsszanak
      sky.intensity = next ? 0.42 : 0.72;
      sun.intensity = next ? 0.5 : 0.85;
      if (!next) {
        fx?.dispose();
        fx = null;
        renderer.shadowMap.needsUpdate = true;
        place();
        return;
      }
      const fresh = !fx || old?.scene !== next.scene;
      fx ??= createRoomFx(THREE, scene, { light, calm });
      if (fresh) {
        fx.faces(next.scene.faces.filter(treatable).map((face) => ({ face, ...(face.kind === "floor" || face.kind === "ceiling" ? { outline: ground } : {}) })));
      }
      fx.motion(next.playing, calm);
      fx.compare(next.compare);
      if (fresh || old?.panels !== next.panels) {
        fx.panels(next.panels);
        renderer.shadowMap.needsUpdate = true;
      }
      if (fresh || old?.paths !== next.paths) fx.paths(next.paths);
      if (fresh || old?.now !== next.now || old?.before !== next.before) fx.heat(next.now, next.before);
      fx.choose(next.chosen);
      place();
      wake();
    },
    motion(still, visible) {
      calm = still;
      seen = visible;
      if (fx && layer) fx.motion(layer.playing, still);
      wake();
    },
    look(c) {
      cam = c;
      place();
    },
    pick(x, y) {
      aim(x, y);
      for (let o = ray.intersectObjects(grips, true)[0]?.object; o; o = o.parent) {
        if (o.userData?.place || o.userData?.thing !== undefined) return o.userData;
      }
      return null;
    },
    floorAt(x, y) {
      aim(x, y);
      const o = ray.ray.origin;
      const d = ray.ray.direction;
      if (d.y > -1e-4) return null;
      const s = -o.y / d.y;
      return { x: o.x + d.x * s, y: o.z + d.z * s };
    },
    labelAt(p) {
      const v = new THREE.Vector3(p.x, p.z, p.y).project(camera);
      return { x: ((v.x + 1) / 2) * canvas.clientWidth, y: ((1 - v.y) / 2) * canvas.clientHeight };
    },
    dispose() {
      cancelAnimationFrame(raf);
      fx?.dispose();
      fx = null;
      for (const g of geos) g.dispose();
      for (const k of kill) k.dispose();
      renderer.dispose();
      renderer.forceContextLoss?.();
    },
  };
}

export function ShapeRoom3d({ t, heat = null }: { t: T; heat?: HeatLayer | null }) {
  const shape = useRoomShapeStore((s) => s.shape);
  const places = useRoomShapeStore((s) => s.places);
  const furniture = useRoomShapeStore((s) => s.furniture);
  const wall = useRoomShapeStore((s) => s.selectedWall);
  const chosen = useRoomShapeStore((s) => s.selectedFurniture);
  const colors = useRoomShapeStore((s) => s.colors);
  const floor = useRoomShapeStore((s) => s.floor);
  const theme = useAppStore((s) => s.resolvedTheme);
  const occluded = useAppStore((s) => s.occluded);
  const calm = useReducedMotion();
  const [onScreen, setOnScreen] = useState(true);
  const canvas = useRef<HTMLCanvasElement | null>(null);
  const scene = useRef<Scene3d | null>(null);
  const [cam, setCam] = useState<Camera>(kept);
  const [ready, setReady] = useState<"wait" | "ok" | "none">("wait");
  const [built, setBuilt] = useState(0);
  const [, redraw] = useState(0);
  kept = cam;

  useEffect(() => {
    let gone = false;
    const cv = canvas.current;
    setReady("wait");
    void loadLocalThree()
      .then((THREE) => {
        if (gone || !cv) return;
        if (!THREE) throw new Error("no_three");
        const cs = getComputedStyle(cv);
        const color = (name: string, fallback: number) => cs.getPropertyValue(name).trim() || fallback;
        scene.current = createScene(THREE, cv, {
          bg: color("--surface-0", 0x0f0d0c),
          line: color("--ink", 0xf4efe9),
          accent: color("--accent-text", 0xfbbf24),
        }, theme.endsWith("light"));
        setReady("ok");
        // Új témánál új jelenet készül: a tartalma is újra kell
        setBuilt((n) => n + 1);
      })
      .catch(() => {
        if (!gone) setReady("none");
      });
    return () => {
      gone = true;
      scene.current?.dispose();
      scene.current = null;
    };
  }, [theme]);

  useEffect(() => {
    if (ready !== "ok") return;
    scene.current?.sync(shape, places, furniture, wall, chosen, { colors, floor });
    redraw((n) => n + 1);
  }, [ready, built, shape, places, furniture, wall, chosen, colors, floor]);

  useEffect(() => {
    if (ready !== "ok") return;
    scene.current?.heat(heat);
    redraw((n) => n + 1);
  }, [ready, built, heat]);

  // Hátulról nézett hely vagy panel kiválasztásakor a szoba odafordul
  const spot = heat?.spots[heat.chosen];
  const facing = heat && spot ? `${heat.chosen}|${heat.panels.length}` : null;
  const faced = useRef<string | null>(null);
  useEffect(() => {
    const first = faced.current === null;
    faced.current = facing;
    const n = spot && heat?.scene.faces[spot.face]?.n;
    const to = first || !facing || !n || useRoomShapeStore.getState().dragging ? null : turnToFace(kept.yaw, n);
    if (to === null) return;
    const from = kept.yaw;
    if (calm) {
      setCam((o) => ({ ...o, yaw: to }));
      return;
    }
    let raf = 0;
    let start = 0;
    const step = (now: number) => {
      start ||= now;
      const t = Math.min(1, (now - start) / 750);
      setCam((o) => ({ ...o, yaw: from + (to - from) * t * t * (3 - 2 * t) }));
      if (t < 1) raf = requestAnimationFrame(step);
    };
    raf = requestAnimationFrame(step);
    const stop = () => cancelAnimationFrame(raf);
    // A felhasználó mozdulata felülírja
    window.addEventListener("pointerdown", stop, { once: true });
    return () => {
      stop();
      window.removeEventListener("pointerdown", stop);
    };
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [facing]);

  useEffect(() => {
    // Takart, elrejtett vagy kigörgetett rajz nem mozog
    const tell = () => scene.current?.motion(calm, onScreen && !occluded && !document.hidden);
    tell();
    document.addEventListener("visibilitychange", tell);
    return () => document.removeEventListener("visibilitychange", tell);
  }, [ready, built, calm, onScreen, occluded]);

  useEffect(() => {
    const cv = canvas.current;
    if (!cv || typeof IntersectionObserver !== "function") return;
    const eye = new IntersectionObserver((e) => setOnScreen(e.at(-1)?.isIntersecting ?? true));
    eye.observe(cv);
    return () => eye.disconnect();
  }, [theme]);

  useEffect(() => {
    if (ready !== "ok") return;
    scene.current?.look(cam);
    redraw((n) => n + 1);
  }, [ready, built, cam]);

  useEffect(() => {
    const cv = canvas.current;
    if (!cv) return;
    const turn = (c: Partial<Camera>) =>
      setCam((o) => ({
        yaw: c.yaw ?? o.yaw,
        pitch: Math.min(1.45, Math.max(0.08, c.pitch ?? o.pitch)),
        zoom: Math.min(3, Math.max(0.5, c.zoom ?? o.zoom)),
      }));
    const onWheel = (e: WheelEvent) => {
      e.preventDefault();
      setCam((o) => ({ ...o, zoom: Math.min(3, Math.max(0.5, o.zoom * Math.exp(-e.deltaY * 0.0012))) }));
    };
    const onDown = (e: PointerEvent) => {
      const s = scene.current;
      if (e.button !== 0 || !s) return;
      cv.setPointerCapture?.(e.pointerId);
      const st = useRoomShapeStore.getState();
      const hit = s.pick(e.clientX, e.clientY);
      const from = s.floorAt(e.clientX, e.clientY);
      st.selectFurniture(hit?.thing ?? null);
      let onMove: (ev: PointerEvent) => void;
      if (hit && from) {
        const at = hit.place ? st.places[hit.place] : st.furniture[hit.thing!]!;
        const off = { x: at.x - from.x, y: at.y - from.y };
        st.setDragging(true);
        onMove = (ev) => {
          const p = s.floorAt(ev.clientX, ev.clientY);
          if (!p) return;
          const to = { x: p.x + off.x, y: p.y + off.y };
          if (hit.place) st.movePlace(hit.place, { ...useRoomShapeStore.getState().places[hit.place], ...to });
          else st.updateFurniture(hit.thing!, to);
        };
      } else {
        const start = { x: e.clientX, y: e.clientY, ...kept };
        onMove = (ev) => turn({ yaw: start.yaw - (ev.clientX - start.x) * 0.006, pitch: start.pitch + (ev.clientY - start.y) * 0.006 });
      }
      const done = () => {
        cv.removeEventListener("pointermove", onMove);
        cv.removeEventListener("pointerup", done);
        cv.removeEventListener("pointercancel", done);
        if (useRoomShapeStore.getState().dragging) useRoomShapeStore.getState().setDragging(false);
      };
      cv.addEventListener("pointermove", onMove);
      cv.addEventListener("pointerup", done);
      cv.addEventListener("pointercancel", done);
    };
    const onKey = (e: KeyboardEvent) => {
      const c = kept;
      const map: Record<string, Partial<Camera> | undefined> = {
        ArrowLeft: { yaw: c.yaw - 0.1 },
        ArrowRight: { yaw: c.yaw + 0.1 },
        ArrowUp: { pitch: c.pitch + 0.08 },
        ArrowDown: { pitch: c.pitch - 0.08 },
        "+": { zoom: c.zoom * 1.1 },
        "-": { zoom: c.zoom / 1.1 },
        Home: HOME,
      };
      const to = map[e.key];
      if (!to) return;
      e.preventDefault();
      e.stopPropagation();
      turn(to);
    };
    const size = new ResizeObserver(() => {
      scene.current?.look(kept);
      redraw((n) => n + 1);
    });
    size.observe(cv);
    cv.addEventListener("wheel", onWheel, { passive: false });
    cv.addEventListener("pointerdown", onDown);
    cv.addEventListener("keydown", onKey);
    return () => {
      size.disconnect();
      cv.removeEventListener("wheel", onWheel);
      cv.removeEventListener("pointerdown", onDown);
      cv.removeEventListener("keydown", onKey);
    };
  }, [theme]);

  const s = scene.current;
  return (
    <div className="aq-shape-3d" data-testid="shape-3d">
      <canvas key={theme} ref={canvas} tabIndex={0} role="img" aria-label={`${t("shape.view3d")}. ${t("shape.hint3d")}`} title={t("shape.hint3d")} hidden={ready === "none"} />
      {ready === "none" && <p className="aq-shape-none">{t("shape.no3d")}</p>}
      {ready === "ok" &&
        s &&
        (["left", "right", "listener"] as const).map((p) => {
          const at = places[p];
          const q = s.labelAt({ ...at, z: at.z + (p === "listener" ? 0.22 : 0.3) });
          return (
            <span key={p} className="aq-shape-label" style={{ left: q.x, top: q.y }} aria-hidden="true">
              {t(PLACE_LABEL_KEY[p])}
            </span>
          );
        })}
      {ready === "ok" &&
        s &&
        heat?.spots.map((q, i) => {
          const at = s.labelAt({ x: q.at[0], y: q.at[1], z: q.at[2] });
          return (
            <button key={i} type="button" className="aq-shape-spot" style={{ left: at.x, top: at.y }} aria-pressed={i === heat.chosen} aria-label={t("shape.spotN", { n: i + 1 })} onClick={() => heat.onChoose(i)} data-testid={`shape-spot-${i}`}>
              {i + 1}
            </button>
          );
        })}
    </div>
  );
}
