/**
 * A „Látvány” nézet típusai és tartós beállításai (böngésző localStorage).
 * Mind az öt látvány saját színvilágot jegyez meg; a tároló hiánya vagy hibás tartalma esetén alapértéket ad.
 */

export const VISUAL_KINDS = ["tube", "tunnel", "funnel", "pearls", "pearltube"] as const;
export type VisualKind = (typeof VISUAL_KINDS)[number];

export const VISUAL_PALETTE_IDS = ["viz", "parazs", "fenyo", "alkony", "jeg", "ezust", "szivarvany"] as const;
export type VisualPaletteId = (typeof VISUAL_PALETTE_IDS)[number];

export type TunnelDirection = "toward" | "away";
export type TunnelMotion = "calm" | "lively";

/** A nézet: elfordítás, billentés (radián) és nagyítás. Magától nem mozog. */
export interface VisualView {
  yaw: number;
  pitch: number;
  zoom: number;
}

export const DEFAULT_VISUAL_VIEWS: Record<VisualKind, VisualView> = {
  tube: { yaw: -0.12, pitch: -0.28, zoom: 1 },
  tunnel: { yaw: 0, pitch: 0, zoom: 1 },
  funnel: { yaw: 0.8, pitch: 0.16, zoom: 1 },
  pearls: { yaw: -0.3, pitch: -0.34, zoom: 1 },
  pearltube: { yaw: -0.12, pitch: -0.28, zoom: 1 },
};

/** A nézet határai: az Alagútban csak körülnézni lehet, a többi szabadon forgatható. */
export function clampView(kind: VisualKind, v: VisualView): VisualView {
  const c = (x: number, m: number) => Math.max(-m, Math.min(m, Number.isFinite(x) ? x : 0));
  const wide = kind !== "tunnel";
  const zoom = Number.isFinite(v.zoom) ? Math.max(0.6, Math.min(2.2, v.zoom)) : 1;
  return { yaw: c(v.yaw, wide ? 1.4 : 0.6), pitch: c(v.pitch, wide ? 1.3 : 0.5), zoom };
}

export interface VisualSettings {
  active: VisualKind;
  palettes: Record<VisualKind, VisualPaletteId>;
  tunnelDirection: TunnelDirection;
  tunnelMotion: TunnelMotion;
  /** Sebességszorzó (0.4 .. 2.0, alap 1.0 = közepes) */
  tunnelSpeed: number;
  /** A csövek forgása a zene üteméhez igazodik; biztos ütem nélkül a beállított idő érvényes */
  turnByBeat: boolean;
  /** Időcső és Gyöngycső átmérője (0.6 .. 2) */
  tubeDiameter: number;
  pearltubeDiameter: number;
  /** Látványonként a nézet, amit a felhasználó egérrel beállított */
  views: Record<VisualKind, VisualView>;
  /** Időcső: egy teljes fordulat ideje másodpercben (4 .. 20, alap 8) */
  tubeTurnSec: number;
  /** Gyöngycső: egy teljes fordulat ideje másodpercben (4 .. 20, alap 12) */
  pearltubeTurnSec: number;
  /** Tölcsér sebességszorzó (0.4 .. 2.0, alap 1.0) */
  funnelSpeed: number;
  /** Gyöngyök sebességszorzó (0.4 .. 2.0, alap 1.0) */
  pearlsSpeed: number;
}

export const STORAGE_VISUAL_SETTINGS = "aqulify_visual_settings";

export const DEFAULT_VISUAL_PALETTES: Record<VisualKind, VisualPaletteId> = {
  tube: "viz",
  tunnel: "viz",
  funnel: "parazs",
  pearls: "szivarvany",
  pearltube: "szivarvany",
};

export const DEFAULT_VISUAL_SETTINGS: VisualSettings = {
  active: "tube",
  palettes: { ...DEFAULT_VISUAL_PALETTES },
  tunnelDirection: "toward",
  tunnelMotion: "calm",
  tunnelSpeed: 1.0,
  turnByBeat: true,
  tubeDiameter: 1.2,
  pearltubeDiameter: 1.6,
  views: DEFAULT_VISUAL_VIEWS,
  tubeTurnSec: 8,
  pearltubeTurnSec: 12,
  funnelSpeed: 1.0,
  pearlsSpeed: 1.0,
};

/** Igaz, ha a látvány külön bal és jobb spektrumot igényel a motortól (`subscribe stereo: 1`). */
export function visualNeedsStereo(kind: VisualKind): boolean {
  return kind === "tunnel" || kind === "funnel";
}

export function isVisualKind(v: unknown): v is VisualKind {
  return typeof v === "string" && (VISUAL_KINDS as readonly string[]).includes(v);
}

export function isVisualPaletteId(v: unknown): v is VisualPaletteId {
  return typeof v === "string" && (VISUAL_PALETTE_IDS as readonly string[]).includes(v);
}

function clampNum(v: unknown, def: number, min: number, max: number): number {
  return typeof v === "number" && Number.isFinite(v) ? Math.min(max, Math.max(min, v)) : def;
}

export function sanitizeVisualSettings(raw: unknown): VisualSettings {
  const out: VisualSettings = {
    ...DEFAULT_VISUAL_SETTINGS,
    palettes: { ...DEFAULT_VISUAL_PALETTES },
    views: { ...DEFAULT_VISUAL_VIEWS },
  };
  if (!raw || typeof raw !== "object") return out;
  const o = raw as Record<string, unknown>;
  if (isVisualKind(o.active)) out.active = o.active;
  if (o.palettes && typeof o.palettes === "object") {
    const pm = o.palettes as Record<string, unknown>;
    for (const k of VISUAL_KINDS) {
      if (isVisualPaletteId(pm[k])) out.palettes[k] = pm[k];
    }
  }
  if (o.tunnelDirection === "toward" || o.tunnelDirection === "away") out.tunnelDirection = o.tunnelDirection;
  if (o.tunnelMotion === "calm" || o.tunnelMotion === "lively") out.tunnelMotion = o.tunnelMotion;
  out.tunnelSpeed = clampNum(o.tunnelSpeed, DEFAULT_VISUAL_SETTINGS.tunnelSpeed, 0.5, 2.0);
  out.tubeTurnSec = Math.round(clampNum(o.tubeTurnSec, DEFAULT_VISUAL_SETTINGS.tubeTurnSec, 4, 20));
  out.pearltubeTurnSec = Math.round(clampNum(o.pearltubeTurnSec, DEFAULT_VISUAL_SETTINGS.pearltubeTurnSec, 4, 20));
  if (typeof o.turnByBeat === "boolean") out.turnByBeat = o.turnByBeat;
  out.tubeDiameter = clampNum(o.tubeDiameter, DEFAULT_VISUAL_SETTINGS.tubeDiameter, 0.6, 2);
  out.pearltubeDiameter = clampNum(o.pearltubeDiameter, DEFAULT_VISUAL_SETTINGS.pearltubeDiameter, 0.6, 2);
  if (o.views && typeof o.views === "object") {
    const vm = o.views as Record<string, Partial<VisualView> | undefined>;
    for (const k of VISUAL_KINDS) {
      const w = vm[k];
      if (w && typeof w === "object") out.views[k] = clampView(k, { ...DEFAULT_VISUAL_VIEWS[k], ...w });
    }
  }
  out.funnelSpeed = clampNum(o.funnelSpeed, DEFAULT_VISUAL_SETTINGS.funnelSpeed, 0.5, 2.0);
  out.pearlsSpeed = clampNum(o.pearlsSpeed, DEFAULT_VISUAL_SETTINGS.pearlsSpeed, 0.5, 2.0);
  return out;
}

export function loadVisualSettings(): VisualSettings {
  try {
    const raw = localStorage.getItem(STORAGE_VISUAL_SETTINGS);
    if (!raw) return { ...DEFAULT_VISUAL_SETTINGS, palettes: { ...DEFAULT_VISUAL_PALETTES } };
    return sanitizeVisualSettings(JSON.parse(raw));
  } catch {
    return { ...DEFAULT_VISUAL_SETTINGS, palettes: { ...DEFAULT_VISUAL_PALETTES } };
  }
}

export function saveVisualSettings(settings: VisualSettings): void {
  try {
    localStorage.setItem(STORAGE_VISUAL_SETTINGS, JSON.stringify(settings));
  } catch {
    // Tároló nélkül csak a munkamenet idejére él
  }
}
