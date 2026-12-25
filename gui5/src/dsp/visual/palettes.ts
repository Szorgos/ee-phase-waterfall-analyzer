/**
 * A „Látvány” nézet hat színvilága (Mélyvíz, Parázs, Sarki fény, Alkony, Jég, Ezüst).
 * A színek és az interpoláció a látványterv mintája alapján készültek; képkockánként nulla allokációval.
 */
import type { VisualPaletteId } from "./types";

export interface VisualPaletteDef {
  id: VisualPaletteId;
  /** i18n kulcs a színvilág nevéhez */
  labelKey: string;
  /** Hex színmegállók 0..1 tartományon */
  stops: readonly string[];
}

export const VISUAL_PALETTES: readonly VisualPaletteDef[] = [
  {
    id: "viz",
    labelKey: "vis.pal.viz",
    stops: ["#2a2170", "#4437b8", "#2f78ea", "#22b9cc", "#5fdc7c", "#f7e65c"],
  },
  {
    id: "parazs",
    labelKey: "vis.pal.parazs",
    stops: ["#4a1c08", "#8f3a0c", "#d9650f", "#ff9d1a", "#ffd65a", "#fff3c4"],
  },
  {
    id: "fenyo",
    labelKey: "vis.pal.fenyo",
    stops: ["#12324a", "#14606b", "#1fa37a", "#5fe08a", "#b9f7a0", "#f3ffd8"],
  },
  {
    id: "alkony",
    labelKey: "vis.pal.alkony",
    stops: ["#2b1a5a", "#6a2b8f", "#c23b86", "#ff6a5c", "#ffb35c", "#ffe9a8"],
  },
  {
    id: "jeg",
    labelKey: "vis.pal.jeg",
    stops: ["#1c2a4a", "#2d5487", "#4f93c9", "#8cc9ea", "#cbeafa", "#ffffff"],
  },
  {
    id: "ezust",
    labelKey: "vis.pal.ezust",
    stops: ["#2c2d30", "#55575c", "#83868c", "#b3b6bb", "#dedfe2", "#ffffff"],
  },
  {
    // Nem a hangerő, hanem a hangmagasság szerint színez (paletteInput)
    id: "szivarvany",
    labelKey: "vis.pal.szivarvany",
    stops: ["#ff4d3d", "#ff7a2e", "#ffc23a", "#7ee06a", "#2fc9d6", "#4f86ff", "#a06bff"],
  },
];

/** Előre feldolgozott, 256 elemű LUT (sRGB 0..1) színpalettánként a gyors, allokációmentes rajzoláshoz. */
const LUT_SIZE = 256;
const LUT_MAP: Record<VisualPaletteId, Float32Array> = {} as Record<VisualPaletteId, Float32Array>;

function parseHexRgb(hex: string): [number, number, number] {
  const r = Number.parseInt(hex.slice(1, 3), 16) / 255;
  const g = Number.parseInt(hex.slice(3, 5), 16) / 255;
  const b = Number.parseInt(hex.slice(5, 7), 16) / 255;
  return [r, g, b];
}

function buildLut(stops: readonly string[]): Float32Array {
  const lut = new Float32Array(LUT_SIZE * 3);
  const n = stops.length;
  // Gamma 2.0 térben interpolálva, majd vissza sRGB-be (a látványterv paletta() képlete szerint)
  const lin = stops.map((s) => {
    const [r, g, b] = parseHexRgb(s);
    return [r * r, g * g, b * b] as const;
  });
  for (let i = 0; i < LUT_SIZE; i++) {
    const t = (i / (LUT_SIZE - 1)) * (n - 1);
    const lo = Math.min(n - 2, Math.floor(t));
    const f = t - lo;
    const a = lin[lo]!;
    const b = lin[lo + 1]!;
    lut[i * 3] = Math.sqrt(a[0] + (b[0] - a[0]) * f);
    lut[i * 3 + 1] = Math.sqrt(a[1] + (b[1] - a[1]) * f);
    lut[i * 3 + 2] = Math.sqrt(a[2] + (b[2] - a[2]) * f);
  }
  return lut;
}

for (const def of VISUAL_PALETTES) {
  LUT_MAP[def.id] = buildLut(def.stops);
}

/**
 * Szín kiolvasása [0..1] értékből az adott színvilágból egy meglévő pufferbe (out[offset..offset+2]).
 * @param gain opcionális fényerő-szorzó (alap 1.0)
 * @param hdr összeadódó fényhez (VisualGlow): lineáris térben, levágás nélkül
 */
export function samplePaletteInto(
  id: VisualPaletteId,
  value: number,
  out: Float32Array,
  offset: number,
  gain = 1.0,
  hdr = false
): void {
  const lut = LUT_MAP[id] ?? LUT_MAP.viz;
  const v = value <= 0 ? 0 : value >= 1 ? 1 : value;
  const idx = Math.round(v * (LUT_SIZE - 1)) * 3;
  if (hdr) {
    out[offset] = lut[idx]! * lut[idx]! * gain;
    out[offset + 1] = lut[idx + 1]! * lut[idx + 1]! * gain;
    out[offset + 2] = lut[idx + 2]! * lut[idx + 2]! * gain;
    return;
  }
  const r = lut[idx]! * gain;
  const g = lut[idx + 1]! * gain;
  const b = lut[idx + 2]! * gain;
  out[offset] = r > 1 ? 1 : r < 0 ? 0 : r;
  out[offset + 1] = g > 1 ? 1 : g < 0 ? 0 : g;
  out[offset + 2] = b > 1 ? 1 : b < 0 ? 0 : b;
}

/** A színskála bemenete: a Szivárvány a hangmagasságot (u) színezi, a többi a hangerőt. */
export function paletteInput(id: VisualPaletteId, level: number, u: number): number {
  return id === "szivarvany" ? u : level;
}

/** Egyszerű teszt- és 2D-segéd: [r, g, b] (0..1) visszaadása. */
export function samplePaletteRgb(id: VisualPaletteId, value: number): [number, number, number] {
  const tmp = new Float32Array(3);
  samplePaletteInto(id, value, tmp, 0, 1.0);
  return [tmp[0]!, tmp[1]!, tmp[2]!];
}

export function getPaletteDef(id: VisualPaletteId): VisualPaletteDef {
  return VISUAL_PALETTES.find((p) => p.id === id) ?? VISUAL_PALETTES[0]!;
}

/** CSS lineáris színátmenet a színválasztó gomb kis színsávjához. */
export function paletteGradientCss(id: VisualPaletteId): string {
  const def = getPaletteDef(id);
  return `linear-gradient(90deg, ${def.stops.join(", ")})`;
}
