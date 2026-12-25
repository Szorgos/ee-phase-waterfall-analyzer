/**
 * Offline Three.js betöltő (kizárólag helyi fájlokból, CDN tiltva – B-01).
 * Telepített elrendezésben a three.min.js a gui/ mappában áll (../three.min.js),
 * forrásfából nyitva pedig a windows/third_party/three/three.min.js alatt.
 */

// Minimális, az élő 3D vízeséshez szükséges Three.js típusleírás (r128 kompatibilis); a mért vízesés rajzolója
// (`views/measure/waterfallScene.ts`) a többi osztályt típus nélkül használja
export interface ThreeRuntime {
  DoubleSide: number;
  Scene: new () => any;
  Color: new (color?: string | number) => any;
  PerspectiveCamera: new (fov: number, aspect: number, near: number, far: number) => any;
  WebGLRenderer: new (params: { canvas: HTMLCanvasElement; antialias?: boolean; preserveDrawingBuffer?: boolean; powerPreference?: string }) => any;
  PlaneGeometry: new (w: number, h: number, wSeg: number, hSeg: number) => any;
  BufferGeometry: new () => any;
  BufferAttribute: new (array: Float32Array | Uint32Array, itemSize: number) => any;
  Float32BufferAttribute: new (array: number[] | Float32Array, itemSize: number) => any;
  MeshBasicMaterial: new (params: Record<string, unknown>) => any;
  LineBasicMaterial: new (params: Record<string, unknown>) => any;
  Mesh: new (geo: any, mat: any) => any;
  LineSegments: new (geo: any, mat: any) => any;
  Vector3: new (x?: number, y?: number, z?: number) => any;
  Matrix4: new () => any;
}

declare global {
  interface Window {
    THREE?: ThreeRuntime;
  }
}

const LOCAL_THREE_CANDIDATES = [
  "../three.min.js",
  "../../windows/third_party/three/three.min.js",
  "./three.min.js",
] as const;

let loadPromise: Promise<ThreeRuntime | null> | null = null;

function tryLoadScript(src: string): Promise<boolean> {
  return new Promise((resolve) => {
    const existing = document.querySelector(`script[data-aq-three="${src}"]`);
    if (existing) {
      resolve(Boolean(window.THREE));
      return;
    }
    const script = document.createElement("script");
    script.src = src;
    script.defer = true;
    script.dataset.aqThree = src;
    script.onload = () => resolve(Boolean(window.THREE));
    script.onerror = () => {
      script.remove();
      resolve(false);
    };
    document.head.appendChild(script);
  });
}

export function loadLocalThree(): Promise<ThreeRuntime | null> {
  if (typeof window === "undefined") return Promise.resolve(null);
  if (window.THREE) return Promise.resolve(window.THREE);
  if (loadPromise) return loadPromise;

  loadPromise = (async () => {
    for (const candidate of LOCAL_THREE_CANDIDATES) {
      const ok = await tryLoadScript(candidate);
      if (ok && window.THREE) return window.THREE;
    }
    return null;
  })();

  return loadPromise;
}
