/**
 * A Fényjáték skálafeliratai, magában a 3D-képben. Nem HTML-réteg: a videokártyás vászon fölött mozgó külön rétegektől
 * a böngészőmotor egyes gépeken egy-egy képdarabot egy pillanatra kihagyott.
 */
import type { ThreeRuntime } from "@/dsp/threeLoader";
import type { VisualKind } from "./types";

export interface ScaleLabel {
  text: string;
  /** hol áll a felirat a ponthoz képest */
  anchor: "below" | "left" | "right";
  axis: "freq" | "level" | "time";
  /** Hz, dB vagy mp */
  value: number;
}

const FREQS = [50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000];
const freqText = (hz: number, unit: boolean) => (hz >= 1000 ? `${hz / 1000}k` : String(hz)) + (unit ? " Hz" : "");

const FREQ_LABELS: readonly ScaleLabel[] = FREQS.map((hz, i) => ({ text: freqText(hz, i === 0), anchor: "below", axis: "freq", value: hz }));
export const PEARL_FREQS = [50, 100, 200, 500, 1000, 2000, 5000, 10000] as const;
export const PEARL_LEVELS = [0, -12, -24] as const;
export const PEARL_TIMES = [0, 2, 5, 10] as const;
const PEARL_LABELS: readonly ScaleLabel[] = [
  ...PEARL_FREQS.map((hz, i): ScaleLabel => ({ text: freqText(hz, i === 0), anchor: "below", axis: "freq", value: hz })),
  ...PEARL_LEVELS.map((db): ScaleLabel => ({ text: db === 0 ? "0 dB" : `\u2212${-db}`, anchor: "left", axis: "level", value: db })),
  ...PEARL_TIMES.map((s): ScaleLabel => ({ text: s === 0 ? "0 s" : `\u2212${s}`, anchor: "right", axis: "time", value: s })),
];

/** Csak ott van felirat, ahol a helynek leolvasható jelentése van. */
export function scaleLabels(kind: VisualKind): readonly ScaleLabel[] {
  if (kind === "pearls") return PEARL_LABELS;
  return kind === "tube" || kind === "pearltube" ? FREQ_LABELS : [];
}

const FONT = '500 {px}px "IBM Plex Mono", ui-monospace, monospace';
const INK = "#a8a39a";

interface Tile {
  mesh: any;
  texture: any;
  material: any;
  w: number;
  h: number;
}

export class LabelLayer {
  private readonly T: any;
  private readonly scene: any;
  private readonly camera: any;
  private readonly geometry: any;
  private tiles: Tile[] = [];
  private key = "";

  static create(THREE: ThreeRuntime): LabelLayer | null {
    const T = THREE as any;
    if (!T.OrthographicCamera || !T.CanvasTexture || typeof document === "undefined") return null;
    try {
      return new LabelLayer(T);
    } catch {
      return null;
    }
  }

  private constructor(T: any) {
    this.T = T;
    this.scene = new T.Scene();
    this.camera = new T.OrthographicCamera(0, 1, 1, 0, -1, 1);
    this.geometry = new T.PlaneGeometry(1, 1);
  }

  /** A feliratok képei csak akkor készülnek újra, ha a szöveg, a méret vagy a képpontsűrűség változott. */
  setLabels(labels: readonly ScaleLabel[], fontPx: number, dpr: number): void {
    const key = `${fontPx}|${dpr}|${labels.map((l) => l.text).join("|")}`;
    if (key === this.key) return;
    this.key = key;
    this.clear();
    for (const l of labels) {
      const canvas = document.createElement("canvas");
      const ctx = canvas.getContext("2d");
      if (!ctx) return;
      const font = FONT.replace("{px}", String(fontPx * dpr));
      ctx.font = font;
      const w = Math.ceil(ctx.measureText(l.text).width / dpr) + 4;
      const h = Math.ceil(fontPx * 1.5);
      canvas.width = Math.ceil(w * dpr);
      canvas.height = Math.ceil(h * dpr);
      ctx.font = font;
      ctx.fillStyle = INK;
      ctx.textAlign = "center";
      ctx.textBaseline = "middle";
      ctx.fillText(l.text, canvas.width / 2, canvas.height / 2);
      const texture = new this.T.CanvasTexture(canvas);
      texture.minFilter = this.T.LinearFilter;
      texture.generateMipmaps = false;
      texture.flipY = false; // a vetítésben lefelé nő az y
      const material = new this.T.MeshBasicMaterial({ map: texture, transparent: true, depthTest: false, depthWrite: false });
      const mesh = new this.T.Mesh(this.geometry, material);
      mesh.scale.set(w, h, 1);
      this.scene.add(mesh);
      this.tiles.push({ mesh, texture, material, w, h });
    }
  }

  /** @param x,y képpont a vászon bal felső sarkától; `inside`: látszik-e */
  place(i: number, anchor: ScaleLabel["anchor"], x: number, y: number, inside: boolean): void {
    const tile = this.tiles[i];
    if (!tile) return;
    const dx = anchor === "left" ? -tile.w / 2 - 6 : anchor === "right" ? tile.w / 2 + 6 : 0;
    const dy = anchor === "below" ? tile.h / 2 + 4 : 0;
    // Egész képpontra igazítva, különben mozgás közben elmosódik
    tile.mesh.position.set(Math.round(x + dx - tile.w / 2) + tile.w / 2, Math.round(y + dy - tile.h / 2) + tile.h / 2, 0);
    tile.mesh.visible = inside;
  }

  render(renderer: any, w: number, h: number): void {
    if (this.tiles.length === 0) return;
    this.camera.left = 0;
    this.camera.right = w;
    this.camera.top = 0;
    this.camera.bottom = h;
    this.camera.updateProjectionMatrix();
    // Lefelé nő az y: a tükrözött vetítéshez a síkok mindkét oldala látszik
    for (const t of this.tiles) t.material.side = this.T.DoubleSide;
    const auto = renderer.autoClear;
    renderer.autoClear = false;
    renderer.setRenderTarget?.(null);
    renderer.render(this.scene, this.camera);
    renderer.autoClear = auto;
  }

  private clear(): void {
    for (const t of this.tiles) {
      this.scene.remove(t.mesh);
      t.texture.dispose();
      t.material.dispose();
    }
    this.tiles = [];
  }

  dispose(): void {
    this.clear();
    this.geometry.dispose();
  }
}
