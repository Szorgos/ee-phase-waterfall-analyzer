/**
 * Profilválasztó kis EQ-görbék: a mentett profil sávjaiból számított valós átvitel (20 Hz – 20 kHz, logaritmikus
 * tengely, 90 pont, rögzített ±12 dB skála). Ugyanazt a képletet használja, mint a nagy EQ-grafikon (`compileBands` +
 * `evalCompiledAt` az `eqMath.ts`-ből), előerősítés nélkül. Az eredmény a `PresetEntry` objektumhoz gyorstárazott.
 */
import { compileBands, evalCompiledAt } from "@/dsp/eqMath";
import type { PresetEntry } from "@/dsp/presets";
import { readProfileChain } from "@/dsp/profileChain";

export const MINI_CURVE_POINTS = 90;
export const MINI_CURVE_F_MIN = 20;
export const MINI_CURVE_F_MAX = 20000;
export const MINI_CURVE_DB_LIMIT = 12;
export const MINI_CURVE_SR = 48000;

/** 90 logaritmikusan elosztott frekvenciapont 20 Hz és 20 kHz között. */
export const MINI_CURVE_FREQS: readonly number[] = Array.from({ length: MINI_CURVE_POINTS }, (_, i) =>
  MINI_CURVE_F_MIN * Math.pow(MINI_CURVE_F_MAX / MINI_CURVE_F_MIN, i / (MINI_CURVE_POINTS - 1))
);

export interface MiniCurveData {
  /** Nyers erősítés dB-ben a 90 ponton (bal vagy közös csatorna), előerősítés nélkül. */
  dbL: Float32Array;
  /** Jobb csatorna dB-ben, csak külön bal/jobb profilnál; egyébként null. */
  dbR: Float32Array | null;
  /** ±12 dB-re vágott értékek a kirajzoláshoz (bal / közös). */
  clampedL: Float32Array;
  /** ±12 dB-re vágott értékek a kirajzoláshoz (jobb), vagy null. */
  clampedR: Float32Array | null;
  /** Igaz, ha a görbe sehol nem tér el 0,05 dB-nél jobban a 0 dB-től. */
  isFlat: boolean;
  /** Igaz, ha a profil Convolver szűrőfájlt is használ (ennek hatása helyben nem számítható ki). */
  hasConvolver: boolean;
  /** Aktív (nem Off) EQ-sávok száma a profilban. */
  activeBandCount: number;
}

const curveCache = new WeakMap<PresetEntry, MiniCurveData>();

/** Tesztekhez: hány görbeszámítás futott le gyorstár-mellélövéssel. */
export const miniCurveEvalStats = { count: 0 };

export function resetMiniCurveEvalCount(): void {
  miniCurveEvalStats.count = 0;
}

/** Igaz, ha a profil Convolver szűrőfájlt használ. */
export function profileHasConvolver(entry: PresetEntry | undefined): boolean {
  if (!entry) return false;
  if (entry.kind === "ir" || Boolean(entry.ir?.id)) return true;
  const rawChain = entry.chain as Record<string, unknown> | undefined;
  if (!rawChain || typeof rawChain !== "object") return false;
  if (rawChain.convolver === true) return true;
  const mods = rawChain.modules as Record<string, unknown> | undefined;
  if (mods && (mods.convolver === 1 || mods.convolver === true)) return true;
  return false;
}

/** Igaz, ha a profil teljes láncában az EQ kifejezetten ki van kapcsolva, vagy tiszta IR-profil. */
export function isEqDisabledInProfile(entry: PresetEntry): boolean {
  if (entry.kind === "ir") return true;
  const rawChain = entry.chain as Record<string, unknown> | undefined;
  if (!rawChain || typeof rawChain !== "object") return false;
  if (rawChain.eq === false || rawChain.eq === 0) return true;
  const chain = readProfileChain(entry);
  const mods = (chain?.modules ?? rawChain.modules) as Record<string, unknown> | undefined;
  if (mods && (mods.eq === 0 || mods.eq === false)) return true;
  return false;
}

function clampDb(db: number): number {
  if (!Number.isFinite(db)) return 0;
  return Math.max(-MINI_CURVE_DB_LIMIT, Math.min(MINI_CURVE_DB_LIMIT, db));
}

/**
 * Egy mentett profil kis EQ-görbéjének kiszámítása (gyorstárazva a `PresetEntry` példányra).
 * Nem olvassa az élő `dspStore` sávjait, csak a mentett profil adatait.
 */
export function computeProfileMiniCurve(entry: PresetEntry): MiniCurveData {
  const cached = curveCache.get(entry);
  if (cached) return cached;

  miniCurveEvalStats.count += 1;

  const hasConvolver = profileHasConvolver(entry);
  const eqDisabled = isEqDisabledInProfile(entry);

  const bandsL = Array.isArray(entry.bands) ? entry.bands : [];
  const hasSplit = Boolean(entry.eqSplit && Array.isArray(entry.bandsR));
  const bandsR = hasSplit ? (entry.bandsR ?? []) : [];

  const activeL = bandsL.filter((b) => b && b.type !== 0).length;
  const activeR = hasSplit ? bandsR.filter((b) => b && b.type !== 0).length : 0;
  const activeBandCount = eqDisabled ? 0 : activeL + activeR;

  const dbL = new Float32Array(MINI_CURVE_POINTS);
  const clampedL = new Float32Array(MINI_CURVE_POINTS);
  let dbR: Float32Array | null = null;
  let clampedR: Float32Array | null = null;
  let maxAbs = 0;

  if (!eqDisabled) {
    const compL = compileBands(bandsL, MINI_CURVE_SR);
    if (compL.length > 0) {
      for (let i = 0; i < MINI_CURVE_POINTS; i++) {
        const db = evalCompiledAt(compL, MINI_CURVE_FREQS[i]!, MINI_CURVE_SR).magDb;
        const safe = Number.isFinite(db) ? db : 0;
        dbL[i] = safe;
        clampedL[i] = clampDb(safe);
        const a = Math.abs(safe);
        if (a > maxAbs) maxAbs = a;
      }
    }

    if (hasSplit) {
      dbR = new Float32Array(MINI_CURVE_POINTS);
      clampedR = new Float32Array(MINI_CURVE_POINTS);
      const compR = compileBands(bandsR, MINI_CURVE_SR);
      if (compR.length > 0) {
        for (let i = 0; i < MINI_CURVE_POINTS; i++) {
          const db = evalCompiledAt(compR, MINI_CURVE_FREQS[i]!, MINI_CURVE_SR).magDb;
          const safe = Number.isFinite(db) ? db : 0;
          dbR[i] = safe;
          clampedR[i] = clampDb(safe);
          const a = Math.abs(safe);
          if (a > maxAbs) maxAbs = a;
        }
      }
    }
  }

  const data: MiniCurveData = {
    dbL,
    dbR,
    clampedL,
    clampedR,
    isFlat: maxAbs < 0.05,
    hasConvolver,
    activeBandCount,
  };
  curveCache.set(entry, data);
  return data;
}

/**
 * SVG `d` útvonal a ±12 dB-re vágott 90 pontból.
 * +12 dB = `padY`, 0 dB = `height / 2`, −12 dB = `height - padY`.
 */
export function buildMiniCurvePath(
  clamped: Float32Array,
  width: number,
  height: number,
  padY = 2
): string {
  const n = clamped.length;
  if (n === 0) return "";
  const usableH = Math.max(1, height - padY * 2);
  const parts: string[] = new Array(n);
  for (let i = 0; i < n; i++) {
    const x = n > 1 ? (i / (n - 1)) * width : 0;
    const db = clamped[i]!;
    const y = padY + ((MINI_CURVE_DB_LIMIT - db) / (2 * MINI_CURVE_DB_LIMIT)) * usableH;
    parts[i] = `${i === 0 ? "M" : "L"}${x.toFixed(1)} ${y.toFixed(1)}`;
  }
  return parts.join(" ");
}

function formatFreqShort(freq: number): string {
  if (freq >= 1000) {
    const khz = freq / 1000;
    const str = khz >= 10 ? Math.round(khz).toString() : khz.toFixed(1).replace(/\.0$/, "");
    return `${str} kHz`;
  }
  return `${Math.round(freq)} Hz`;
}

function formatSignedDb(db: number): string {
  const rounded = Math.round(db);
  if (rounded > 0) return `+${rounded} dB`;
  if (rounded < 0) return `−${Math.abs(rounded)} dB`;
  return "0 dB";
}

type TranslateFn = (key: string, vars?: Record<string, string | number>) => string;

/**
 * Képernyőolvasónak szánt rövid szöveges összefoglaló a görbe két legnagyobb eltéréséről
 * (pl. „mélykiemelés 60 Hz-nél +4 dB, vágás 230 Hz-nél −4 dB”; laposnál „nem módosít”).
 */
export function describeMiniCurve(data: MiniCurveData, t: TranslateFn): string {
  // Csatornánként a nagyobb abszolút eltérésű értéket nézzük
  const combined = new Float32Array(MINI_CURVE_POINTS);
  for (let i = 0; i < MINI_CURVE_POINTS; i++) {
    const l = data.dbL[i]!;
    const r = data.dbR ? data.dbR[i]! : 0;
    combined[i] = Math.abs(r) > Math.abs(l) ? r : l;
  }

  // Jelölt pontok: minden >= 0,5 dB eltérésű helyi szélsőérték (vagy szélső pont)
  const candidates: Array<{ idx: number; freq: number; db: number; abs: number }> = [];
  for (let i = 0; i < MINI_CURVE_POINTS; i++) {
    const v = combined[i]!;
    const a = Math.abs(v);
    if (a < 0.5) continue;
    const prev = i > 0 ? Math.abs(combined[i - 1]!) : -1;
    const next = i < MINI_CURVE_POINTS - 1 ? Math.abs(combined[i + 1]!) : -1;
    if (a >= prev && a >= next) {
      candidates.push({ idx: i, freq: MINI_CURVE_FREQS[i]!, db: v, abs: a });
    }
  }

  if (candidates.length === 0) {
    // Ha volt >= 0,5 dB, de monoton volt, keressük a globális maximumot
    let bestIdx = -1;
    let bestAbs = 0.5;
    for (let i = 0; i < MINI_CURVE_POINTS; i++) {
      const a = Math.abs(combined[i]!);
      if (a >= bestAbs) {
        bestAbs = a;
        bestIdx = i;
      }
    }
    if (bestIdx < 0) return t("preset.curveFlat");
    candidates.push({
      idx: bestIdx,
      freq: MINI_CURVE_FREQS[bestIdx]!,
      db: combined[bestIdx]!,
      abs: bestAbs,
    });
  }

  // Legnagyobb eltérések szerint csökkenő, legalább 0,5 oktáv távolsággal
  candidates.sort((a, b) => b.abs - a.abs);
  const picked: typeof candidates = [];
  for (const c of candidates) {
    if (picked.length >= 2) break;
    const tooClose = picked.some((p) => Math.abs(Math.log2(c.freq / p.freq)) < 0.5);
    if (!tooClose) picked.push(c);
  }

  if (picked.length === 0) return t("preset.curveFlat");

  return picked
    .map((p) => {
      const freq = formatFreqShort(p.freq);
      const db = formatSignedDb(p.db);
      if (p.db < 0) return t("preset.curveCut", { freq, db });
      if (p.freq < 250) return t("preset.curveBoostBass", { freq, db });
      if (p.freq > 4000) return t("preset.curveBoostTreble", { freq, db });
      return t("preset.curveBoostMid", { freq, db });
    })
    .join(", ");
}
