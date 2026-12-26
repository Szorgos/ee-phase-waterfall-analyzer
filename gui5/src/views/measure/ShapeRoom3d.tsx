/**
 * „Bármilyen alak · 3D”: a szoba térben, a falakkal, a ferde mennyezettel, a hangfalakkal és a bútorokkal. Húzással
 * forgatható, görgővel nagyítható; a hangfal, a hallgató és a bútor megfogható, és a padlón arrébb húzható. A kamera
 * felőli falak átlátszók. Csak akkor rajzol, ha változott valami; elhagyáskor elengedi a WebGL-t.
 */
import { useEffect, useRef, useState } from "react";
import { FURNITURE_MODELS, FURNITURE_PALETTE, type ModelKind } from "@/assets/furniture";
import { furnitureSize, type FurnitureKind, type PlacedFurniture } from "@/dsp/roomFurnish";
import { ceilingOf, insidePlan, planOutline, shapeBounds, wallPoints, type RoomShape } from "@/dsp/roomShape";
import type { RoomPlace, RoomPoint } from "@/dsp/roomModes";
import { loadLocalThree } from "@/dsp/threeLoader";
import { useAppStore } from "@/store/appStore";
import { PLACE_LABEL_KEY } from "@/views/measure/RoomPlanDrawing";
import { useRoomShapeStore } from "@/views/measure/roomShapeStore";
import type { T } from "@/views/measure/useMeasureModel";

/* eslint-disable @typescript-eslint/no-explicit-any */
type Any = any;

interface Camera {
  yaw: number;
  pitch: number;
  zoom: number;
}
const HOME: Camera = { yaw: 0.55, pitch: 0.62, zoom: 1 };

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

interface Scene3d {
  sync(shape: RoomShape, places: Record<RoomPlace, RoomPoint>, furniture: readonly PlacedFurniture[], wall: number, thing: number | null): void;
  look(c: Camera): void;
  dispose(): void;
  /** Mit fogott meg az egér, és hol a padlón. */
  pick(x: number, y: number): { place?: RoomPlace; thing?: number } | null;
  floorAt(x: number, y: number): { x: number; y: number } | null;
  labelAt(p: RoomPoint): { x: number; y: number };
}

function createScene(THREE: Any, canvas: HTMLCanvasElement, colors: Record<"bg" | "line" | "accent", string | number>): Scene3d {
  const renderer = new THREE.WebGLRenderer({ canvas, antialias: true });
  renderer.outputEncoding = THREE.sRGBEncoding;
  renderer.shadowMap.enabled = true;
  renderer.shadowMap.type = THREE.PCFSoftShadowMap;
  const scene = new THREE.Scene();
  const linear = (c: string | number) => new THREE.Color(c).convertSRGBToLinear();
  scene.background = new THREE.Color(colors.bg); // a háttér nem megy át a színtér-átalakításon
  const camera = new THREE.PerspectiveCamera(30, 1, 0.1, 120);
  scene.add(new THREE.HemisphereLight(0xf4f1ec, 0x5a524a, 0.72));
  const sun = new THREE.DirectionalLight(0xfff4e4, 0.85);
  sun.castShadow = true;
  sun.shadow.mapSize.set(2048, 2048);
  sun.shadow.bias = -0.0006;
  scene.add(sun, sun.target);

  const world = new THREE.Group();
  scene.add(world);
  const kill: Array<{ dispose(): void }> = [];
  const keep = <M extends { dispose(): void }>(m: M): M => (kill.push(m), m);
  const cache = new Map<ModelKind, Any>();
  const mat = (color: string | number, extra: object = {}) => keep(new THREE.MeshStandardMaterial({ color: linear(color), roughness: 0.92, ...extra }));
  const M = {
    floor: mat(0x7d6c5b),
    plank: mat(0x67594b),
    wall: mat(0x7b736b, { side: THREE.DoubleSide }),
    glass: mat(0x9b9187, { side: THREE.DoubleSide, transparent: true, opacity: 0.12, depthWrite: false }),
    pick: keep(new THREE.MeshBasicMaterial({ color: linear(colors.accent), side: THREE.DoubleSide, transparent: true, opacity: 0.09, depthWrite: false })),
    slope: keep(new THREE.MeshBasicMaterial({ color: linear(colors.accent), side: THREE.DoubleSide, transparent: true, opacity: 0.14, depthWrite: false })),
    line: keep(new THREE.LineBasicMaterial({ color: linear(colors.line), transparent: true, opacity: 0.75 })),
    accent: keep(new THREE.LineBasicMaterial({ color: linear(colors.accent) })),
    model: keep(new THREE.MeshStandardMaterial({ vertexColors: true, roughness: 0.92 })),
    dark: mat(0x1f1b19, { roughness: 0.6 }),
    box: mat(0x3b2f27),
    cone: mat(0xb8aca0, { roughness: 0.4 }),
    wood: mat(0x5b4637),
    cloth: mat(0xcbbfae),
    rug: mat(0xa08d78),
    rugEdge: mat(0x7f6d5b),
    ear: keep(new THREE.MeshStandardMaterial({ color: linear(colors.accent), roughness: 0.6 })),
  };
  const books = [0x8c5a3c, 0x6f7f78, 0xb89b6a, 0x54606e, 0xa8907a, 0x7a4a3a].map((c) => mat(c));
  let geos: Array<{ dispose(): void }> = [];
  const geo = <G extends { dispose(): void }>(g: G): G => (geos.push(g), g);
  let bounds = { x0: 0, y0: 0, x1: 4, y1: 5 };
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

  const model = (kind: ModelKind) => {
    let g = cache.get(kind);
    if (!g) {
      const d = decode(kind);
      g = keep(new THREE.BufferGeometry());
      const c = new Float32Array(d.pos.length);
      const shades = FURNITURE_PALETTE.map((h) => linear(h));
      d.tint.forEach((t, i) => shades[t].toArray(c, i * 3));
      g.setAttribute("position", new THREE.BufferAttribute(d.pos, 3));
      g.setAttribute("normal", new THREE.BufferAttribute(d.normal, 3));
      g.setAttribute("color", new THREE.BufferAttribute(c, 3));
      g.setIndex(new THREE.BufferAttribute(d.index, 1));
      cache.set(kind, g);
    }
    return g;
  };

  const thing = (f: PlacedFurniture): Any => {
    const [w, d, h] = furnitureSize(f);
    const g = new THREE.Group();
    if (hasModel(f.kind)) {
      const o = mesh(model(f.kind), M.model);
      o.scale.set(w, h, d);
      g.add(o);
    } else if (f.kind === "rug") {
      box(g, w, 0.012, d, 0, 0.007, 0, M.rugEdge);
      box(g, w - 0.16, 0.014, d - 0.16, 0, 0.008, 0, M.rug);
    } else if (f.kind === "curtain") {
      const n = Math.max(3, Math.round(w / 0.09));
      const c = geo(new THREE.CylinderGeometry(d / 2.2, d / 2.2, h - 0.1, 10));
      for (let i = 0; i < n; i++) {
        const o = mesh(c, M.cloth);
        o.position.set(-w / 2 + ((i + 0.5) * w) / n, h / 2 - 0.02, 0);
        g.add(o);
      }
      box(g, w + 0.16, 0.03, 0.03, 0, h, 0, M.dark);
    } else if (f.kind === "wardrobe") {
      box(g, w, h, d, 0, h / 2, 0, M.wood);
      const n = Math.max(2, Math.round(w / 0.6));
      for (let i = 1; i < n; i++) box(g, 0.012, h - 0.08, 0.01, -w / 2 + (i * w) / n, h / 2, d / 2 + 0.002, M.dark);
    } else {
      // könyvespolc
      box(g, w, h, 0.02, 0, h / 2, -d / 2 + 0.01, M.wood);
      for (const s of [-1, 1]) box(g, 0.03, h, d, (s * (w - 0.03)) / 2, h / 2, 0, M.wood);
      const rows = Math.max(2, Math.round(h / 0.37));
      for (let r = 0; r <= rows; r++) box(g, w, 0.025, d, 0, 0.0125 + (r * (h - 0.025)) / rows, 0, M.wood);
      for (let r = 0; r < rows; r++) {
        let x = -w / 2 + 0.04;
        for (let q = r * 7; x < w / 2 - 0.12; q++) {
          const bw = 0.03 + ((q * 37) % 5) * 0.008;
          const bh = Math.min(h / rows - 0.05, 0.2 + ((q * 53) % 7) * 0.016);
          box(g, bw, bh, d * 0.66, x + bw / 2, 0.03 + (r * (h - 0.025)) / rows + bh / 2, 0.02, books[(q * 31) % 6]);
          x += bw + 0.004;
        }
      }
    }
    g.position.set(f.x, 0, f.y);
    g.rotation.y = (-f.turn * Math.PI) / 180;
    return g;
  };

  const speaker = (p: RoomPoint, to: RoomPoint) => {
    const g = new THREE.Group();
    // A p a hangszóró közepe; a doboz körülötte, magas helynél lábon áll
    const h = Math.max(0.36, Math.min(1.05, p.z + 0.16));
    const top = p.z + 0.16;
    box(g, 0.22, Math.min(h, top), 0.28, 0, top - Math.min(h, top) / 2, 0, M.box);
    if (top - h > 0.02) box(g, 0.06, top - h, 0.06, 0, (top - h) / 2, 0, M.dark);
    for (const [y, r] of [
      [p.z + 0.07, 0.03],
      [p.z - 0.05, 0.075],
    ] as const) {
      const c = mesh(geo(new THREE.CylinderGeometry(r, r, 0.02, 24)), M.cone);
      c.rotation.x = Math.PI / 2;
      c.position.set(0, y, 0.145);
      g.add(c);
    }
    g.position.set(p.x, 0, p.y);
    g.rotation.y = Math.atan2(to.x - p.x, to.y - p.y);
    return g;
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
    renderer.render(scene, camera);
  };

  const ray = new THREE.Raycaster();
  const aim = (x: number, y: number) => {
    const r = canvas.getBoundingClientRect();
    ray.setFromCamera(new THREE.Vector2(((x - r.left) / r.width) * 2 - 1, 1 - ((y - r.top) / r.height) * 2), camera);
  };
  let grips: Any[] = [];

  return {
    sync(shape, places, furniture, wall, selected) {
      world.clear();
      for (const g of geos) g.dispose();
      geos = [];
      grips = [];
      walls = [];
      const outline = planOutline(shape);
      bounds = shapeBounds(outline);
      height = shape.height;
      const c = shape.corners;
      const n = c.length;
      const top = ceilingOf(shape);
      let area = 0;
      for (let i = 0; i < n; i++) area += c[i]!.x * c[(i + 1) % n]!.y - c[(i + 1) % n]!.x * c[i]!.y;
      const turn = Math.sign(area) || 1;

      const plan = new THREE.Shape(outline.map((p) => new THREE.Vector2(p.x, -p.y)));
      const floor = mesh(geo(new THREE.ExtrudeGeometry(plan, { depth: 0.08, bevelEnabled: false })), M.floor, false);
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
          const steps = shape.slopes.length > 0 ? Math.max(1, Math.ceil(len / 0.1)) : 1;
          const edge: number[][] = [];
          for (let s = 0; s <= steps; s++) {
            const u = Math.min(1 - 1e-4, Math.max(1e-4, s / steps));
            const x = a.x + (b.x - a.x) * u;
            const y = a.y + (b.y - a.y) * u;
            edge.push([a.x + ((b.x - a.x) * s) / steps, top(x + nx * 1e-3, y + ny * 1e-3), a.y + ((b.y - a.y) * s) / steps]);
          }
          const strip: number[] = [];
          for (let s = 0; s < steps; s++) {
            const [p, r] = [edge[s]!, edge[s + 1]!];
            strip.push(p[0]!, 0, p[2]!, r[0]!, 0, r[2]!, r[0]!, r[1]!, r[2]!, p[0]!, 0, p[2]!, r[0]!, r[1]!, r[2]!, p[0]!, p[1]!, p[2]!);
          }
          const g = geo(new THREE.BufferGeometry());
          g.setAttribute("position", new THREE.Float32BufferAttribute(strip, 3));
          g.computeVertexNormals();
          const solid = mesh(g, M.wall, false);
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
          const q = [[-w / 2, -d / 2], [w / 2, -d / 2], [w / 2, d / 2], [-w / 2, d / 2], [-w / 2, -d / 2]].map(([x, z]) => [x! * 1.04, 0.03, z! * 1.04]);
          const ring = line(q, M.accent);
          ring.position.copy(o.position);
          ring.rotation.copy(o.rotation);
          world.add(ring);
        }
      });
      for (const p of ["left", "right"] as const) {
        const o = speaker(places[p], places.listener);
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
      place();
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
      for (const g of geos) g.dispose();
      for (const k of kill) k.dispose();
      renderer.dispose();
      renderer.forceContextLoss?.();
    },
  };
}

export function ShapeRoom3d({ t }: { t: T }) {
  const shape = useRoomShapeStore((s) => s.shape);
  const places = useRoomShapeStore((s) => s.places);
  const furniture = useRoomShapeStore((s) => s.furniture);
  const wall = useRoomShapeStore((s) => s.selectedWall);
  const chosen = useRoomShapeStore((s) => s.selectedFurniture);
  const theme = useAppStore((s) => s.resolvedTheme);
  const canvas = useRef<HTMLCanvasElement | null>(null);
  const scene = useRef<Scene3d | null>(null);
  const [cam, setCam] = useState<Camera>(kept);
  const [ready, setReady] = useState<"wait" | "ok" | "none">("wait");
  const [, redraw] = useState(0);
  kept = cam;

  useEffect(() => {
    let gone = false;
    const cv = canvas.current;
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
        });
        setReady("ok");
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
    scene.current?.sync(shape, places, furniture, wall, chosen);
    redraw((n) => n + 1);
  }, [ready, shape, places, furniture, wall, chosen, theme]);

  useEffect(() => {
    if (ready !== "ok") return;
    scene.current?.look(cam);
    redraw((n) => n + 1);
  }, [ready, cam]);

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
  }, []);

  const s = scene.current;
  return (
    <div className="aq-shape-3d" data-testid="shape-3d">
      <canvas ref={canvas} tabIndex={0} role="img" aria-label={`${t("shape.view3d")}. ${t("shape.hint3d")}`} title={t("shape.hint3d")} hidden={ready === "none"} />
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
    </div>
  );
}
