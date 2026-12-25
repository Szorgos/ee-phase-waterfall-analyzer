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

export interface VisualSettings {
  active: VisualKind;
  palettes: Record<VisualKind, VisualPaletteId>;
  tunnelDirection: TunnelDirection;
  tunnelMotion: TunnelMotion;
  /** Sebességszorzó (0.4 .. 2.0, alap 1.0 = közepes) */
  tunnelSpeed: number;
  /** Időcső: egy teljes fordulat ideje másodpercben (4 .. 12, alap 4) */
  tubeTurnSec: number;
  /** Gyöngycső: egy teljes fordulat ideje másodpercben (4 .. 12, alap 7) */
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
  tubeTurnSec: 4,
  pearltubeTurnSec: 7,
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
  out.tunnelSpeed = clampNum(o.tunnelSpeed, DEFAULT_VISUAL_SETTINGS.tunnelSpeed, 0.4, 2.0);
  out.tubeTurnSec = Math.round(clampNum(o.tubeTurnSec, DEFAULT_VISUAL_SETTINGS.tubeTurnSec, 4, 12));
  out.pearltubeTurnSec = Math.round(clampNum(o.pearltubeTurnSec, DEFAULT_VISUAL_SETTINGS.pearltubeTurnSec, 4, 12));
  out.funnelSpeed = clampNum(o.funnelSpeed, DEFAULT_VISUAL_SETTINGS.funnelSpeed, 0.4, 2.0);
  out.pearlsSpeed = clampNum(o.pearlsSpeed, DEFAULT_VISUAL_SETTINGS.pearlsSpeed, 0.4, 2.0);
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
