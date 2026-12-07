/**
 * A letöltött AutoEq-mérések és -célgörbék helyi másolata (a felhasználó gépén, `localStorage`), hogy a
 * fejhallgató-korrekció újranyitáskor hálózat nélkül is működjön. A tárolóba és a telepítőbe semmilyen görbe nem
 * kerül: csak az kerül ide, amit a felhasználó kattintására letöltöttünk.
 *
 * Sorrend: előbb a helyi másolat, ha van; ha nincs, letöltés (csak a hívó kattintására) és mentés.
 */
import { FrParseError, MIN_FR_POINTS, type FrCurve } from "@/dsp/headphoneTarget";
import {
  AutoEqDownloadError,
  downloadAutoEqMeasurement,
  downloadAutoEqTarget,
  type AutoEqTargetName,
  type IndexItemLike,
} from "@/dsp/rigMap";

const PREFIX = "aqulify_hpfr_v1:";
const INDEX_KEY = "aqulify_hpfr_v1_index";
/** Legfeljebb ennyi görbe marad meg (a legrégebben használt törlődik); egy görbe kb. 10–20 KB. */
export const HP_CURVE_CACHE_MAX = 60;

export type CurveOrigin = "download" | "cache";

export interface CurveLoadResult {
  curve: FrCurve;
  origin: CurveOrigin;
  /** A helyi másolat mentésének ideje (ISO), letöltésnél a mostani idő. */
  savedAt: string;
}

interface StoredCurve {
  f: number[];
  d: number[];
  at: string;
}

export function measurementCacheKey(item: IndexItemLike): string {
  return `m:${item.path}`;
}

export function targetCacheKey(name: AutoEqTargetName): string {
  return `t:${name}`;
}

function storage(): Storage | null {
  try {
    return typeof localStorage !== "undefined" ? localStorage : null;
  } catch {
    return null;
  }
}

function readIndex(st: Storage): string[] {
  try {
    const raw = st.getItem(INDEX_KEY);
    const arr: unknown = raw ? JSON.parse(raw) : [];
    return Array.isArray(arr) ? arr.filter((k): k is string => typeof k === "string") : [];
  } catch {
    return [];
  }
}

function touchIndex(st: Storage, key: string): string[] {
  const idx = readIndex(st).filter((k) => k !== key);
  idx.push(key);
  return idx;
}

function isValidCurve(c: StoredCurve): boolean {
  if (!Array.isArray(c.f) || !Array.isArray(c.d) || c.f.length !== c.d.length) return false;
  if (c.f.length < MIN_FR_POINTS) return false;
  for (let i = 0; i < c.f.length; i++) {
    const f = c.f[i];
    const d = c.d[i];
    if (typeof f !== "number" || typeof d !== "number" || !Number.isFinite(f) || !Number.isFinite(d) || f <= 0) {
      return false;
    }
    if (i > 0 && f <= c.f[i - 1]!) return false;
  }
  return true;
}

/** A helyi másolat beolvasása; hibás vagy hiányzó bejegyzésre null. */
export function readCachedCurve(key: string): { curve: FrCurve; savedAt: string } | null {
  const st = storage();
  if (!st) return null;
  try {
    const raw = st.getItem(PREFIX + key);
    if (!raw) return null;
    const c = JSON.parse(raw) as StoredCurve;
    if (!c || !isValidCurve(c)) return null;
    try {
      st.setItem(INDEX_KEY, JSON.stringify(touchIndex(st, key)));
    } catch {
      // A használati sorrend frissítése nem kötelező
    }
    return { curve: { freq: c.f, db: c.d }, savedAt: typeof c.at === "string" ? c.at : "" };
  } catch {
    return null;
  }
}

/**
 * Görbe mentése. Ha a tár megtelt, a legrégebben használt bejegyzéseket törli, és újra megpróbálja.
 * Visszatérés: sikerült-e menteni.
 */
export function writeCachedCurve(key: string, curve: FrCurve, savedAt = new Date().toISOString()): boolean {
  const st = storage();
  if (!st) return false;
  const payload: StoredCurve = {
    f: curve.freq.map((f) => Math.round(f * 100) / 100),
    d: curve.db.map((d) => Math.round(d * 1000) / 1000),
    at: savedAt,
  };
  // A kerekítés két szomszédos frekvenciát egybe is ejthet: ilyenkor a pontos értékeket mentjük.
  if (!isValidCurve(payload)) {
    payload.f = curve.freq.slice();
    payload.d = curve.db.slice();
  }
  const json = JSON.stringify(payload);
  let idx = touchIndex(st, key);
  for (let attempt = 0; attempt < 8; attempt++) {
    while (idx.length > HP_CURVE_CACHE_MAX) {
      const old = idx.shift()!;
      try {
        st.removeItem(PREFIX + old);
      } catch {
        // Figyelmen kívül hagyható
      }
    }
    try {
      st.setItem(PREFIX + key, json);
      st.setItem(INDEX_KEY, JSON.stringify(idx));
      return true;
    } catch {
      // Megtelt a tár: a legrégebbi (nem a mostani) bejegyzések törlése, majd újra
      const victims = idx.filter((k) => k !== key).slice(0, Math.max(1, Math.ceil(idx.length / 4)));
      if (victims.length === 0) return false;
      for (const v of victims) {
        try {
          st.removeItem(PREFIX + v);
        } catch {
          // Figyelmen kívül hagyható
        }
      }
      idx = idx.filter((k) => !victims.includes(k));
    }
  }
  return false;
}

/** A letöltés hibájának osztálya a felület számára. */
export type HpLoadErrorKind = "network" | "http" | "parse" | "no_raw";

export interface HpLoadErrorInfo {
  kind: HpLoadErrorKind;
  /** HTTP-hibánál a státuszkód. */
  status?: number;
}

export function classifyLoadError(e: unknown): HpLoadErrorInfo {
  if (e instanceof AutoEqDownloadError) {
    if (e.code === "no_raw_measurement") return { kind: "no_raw" };
    const m = /^http_(\d+)$/.exec(e.code);
    if (m) return { kind: "http", status: Number(m[1]) };
  }
  if (e instanceof FrParseError) return { kind: "parse" };
  // A `fetch` hálózati hibája (TypeError: Failed to fetch / Load failed) és minden más váratlan hiba
  return { kind: "network" };
}

async function loadWithCache(key: string, download: () => Promise<FrCurve>): Promise<CurveLoadResult> {
  const cached = readCachedCurve(key);
  if (cached) return { curve: cached.curve, origin: "cache", savedAt: cached.savedAt };
  const curve = await download();
  const savedAt = new Date().toISOString();
  writeCachedCurve(key, curve, savedAt);
  return { curve, origin: "download", savedAt };
}

/** Nyers mérés: helyi másolatból, vagy letöltéssel (csak felhasználói kattintásra hívandó). */
export function loadAutoEqMeasurement(item: IndexItemLike): Promise<CurveLoadResult> {
  return loadWithCache(measurementCacheKey(item), () => downloadAutoEqMeasurement(item));
}

/** Célgörbe: helyi másolatból, vagy letöltéssel (csak felhasználói kattintásra hívandó). */
export function loadAutoEqTarget(name: AutoEqTargetName): Promise<CurveLoadResult> {
  return loadWithCache(targetCacheKey(name), () => downloadAutoEqTarget(name));
}
