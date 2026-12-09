/**
 * Profilok (presets) kezelése és APO export – veszteségmentesen kompatibilis a 4.0 presets.json szerkezetével.
 * Forrás: gui_integrated_system.html (normBand L11786, eqSnapshot L17838, sanitizePresetsDoc L17877, applyPresetData L17988).
 */
import type { EqBandPayload } from "@/ws/protocol";

/** A motor által egyszerre feldolgozható maximális EQ-sávszám (include/param_block.hpp: kMaxEqBands). */
export const MOTOR_MAX_EQ_BANDS = 32;

/** Régi szöveges sávtípusok átalakítása LSP típuskódra (gui_integrated_system.html L11786). */
export const LEGACY_TYPES: Readonly<Record<string, number>> = {
  peaking: 1,
  lowshelf: 5,
  highshelf: 3,
  lowpass: 4,
  highpass: 2,
};

export type PresetKind = "manual" | "autoeq" | "import" | "room" | "ir" | (string & {});

export interface PresetIrRef {
  id: string;
  name?: string;
  sr?: number;
  ch?: number;
  frames?: number;
  [extra: string]: unknown;
}

export interface PresetEntry {
  kind?: PresetKind;
  bands: EqBandPayload[];
  bandsR?: EqBandPayload[];
  eqSplit?: boolean;
  preamp?: number;
  eqMode?: number;
  ir?: PresetIrRef;
  created?: string;
  updated?: string;
  delayLMs?: number;
  delayRMs?: number;
  [extra: string]: unknown;
}

export interface PresetsDoc {
  version: number;
  active: string | null;
  presets: Record<string, PresetEntry>;
  [extra: string]: unknown;
}

const STORAGE_PRESETS = "aether_presets";
const MAX_NAME_LEN = 120;

export function emptyPresetsDoc(): PresetsDoc {
  return { version: 1, active: null, presets: {} };
}

function clampFinite(val: unknown, lo: number, hi: number, fallback: number): number {
  const n = Number(val);
  if (!Number.isFinite(n)) return fallback;
  return Math.min(hi, Math.max(lo, n));
}

function clampInt(val: unknown, lo: number, hi: number, fallback: number): number {
  const n = Number(val);
  if (!Number.isFinite(n)) return fallback;
  return Math.min(hi, Math.max(lo, Math.trunc(n)));
}

/**
 * Egyetlen EQ-sáv normalizálása a 4.0 `normBand` szabályai szerint:
 * - szöveges típus (`peaking`, `lowshelf`, `highshelf`, `lowpass`, `highpass`) → LSP szám, `mode = 6` (APO DR), `slope = 0`;
 * - tartomány-korlátozás: `type 0..11`, `mode 0..6`, `slope 0..3`, `width` alapérték `4.0`;
 * - `NaN` soha nem kerülhet a kimenetbe.
 */
export function normBand(raw: unknown): EqBandPayload | null {
  if (!raw || typeof raw !== "object") return null;
  const b = raw as Record<string, unknown>;
  const legacy = typeof b.type === "string";

  const type = legacy
    ? (LEGACY_TYPES[b.type as string] ?? LEGACY_TYPES[(b.type as string).toLowerCase()] ?? 1)
    : clampInt(b.type, 0, 11, 1);
  const mode = legacy ? 6 : clampInt(b.mode === undefined ? 0 : b.mode, 0, 6, 0);
  const slope = legacy ? 0 : clampInt(b.slope ?? 0, 0, 3, 0);
  const freq = clampFinite(b.freq, 10, 24000, 1000);
  const gain = clampFinite(b.gain, -36, 36, 0);
  // BWC módú (2, 3) felül- és aluláteresztőnél a q a jóság-eltérés: 0 = pontos Butterworth (a meredekséggel
  // importált szűrő ezt kapja), ezért ott a 0 is érvényes; máshol marad a 0,05-ös alsó határ.
  const bwcPass = (type === 2 || type === 4) && (mode === 2 || mode === 3);
  const q = clampFinite(b.q, bwcPass ? 0 : 0.05, 100, 1.0);
  const width =
    b.width === undefined || b.width === null
      ? 4.0
      : clampFinite(b.width, 0.01, 12, 4.0);

  return { type, mode, slope, freq, gain, q, width };
}

/** Régi szöveges vagy numerikus EQ-mód normalizálása (0..3). */
export function normEqMode(m: unknown): number {
  if (typeof m === "number" && Number.isFinite(m)) {
    return Math.max(0, Math.min(3, Math.trunc(m)));
  }
  if (typeof m === "string") {
    const low = m.toLowerCase();
    if (low === "iir") return 0;
    if (low === "fir") return 1;
    if (low === "fft") return 2;
    if (low === "spm") return 3;
    return 1;
  }
  return 0;
}

export function bandsSignature(bands: readonly EqBandPayload[]): string {
  return bands
    .map((raw) => {
      const b = normBand(raw) ?? {
        type: 1,
        mode: 0,
        slope: 0,
        freq: 1000,
        gain: 0,
        q: 1,
        width: 4,
      };
      return `${b.type},${b.mode},${b.slope},${b.freq.toFixed(2)},${b.gain.toFixed(2)},${b.q.toFixed(3)},${b.width.toFixed(3)}`;
    })
    .join(";");
}

function normalizeBandList(list: readonly unknown[]): EqBandPayload[] {
  const out: EqBandPayload[] = [];
  for (const item of list) {
    const nb = normBand(item);
    if (nb) out.push(nb);
  }
  return out;
}

/**
 * A presets dokumentum tisztítása adatvesztés nélkül:
 * - Minden ismeretlen mező (doc-szinten és profilszinten is) változatlanul megmarad.
 * - Csak az érvénytelen bejegyzéseket (nem objektum, üres név, hiányzó bands tömb) dobja el.
 * - Sávszámot nem vág 32-re (a motor 32-es korlátját betöltéskor külön jelezzük).
 * - NaN értékek nem kerülhetnek a kimenetbe.
 */
export function sanitizePresetsDoc(raw: unknown): PresetsDoc {
  let obj: unknown = raw;
  if (typeof raw === "string") {
    try {
      obj = JSON.parse(raw);
    } catch {
      return emptyPresetsDoc();
    }
  }
  if (!obj || typeof obj !== "object" || Array.isArray(obj)) return emptyPresetsDoc();
  const rec = obj as Record<string, unknown>;
  const rawPresets = rec.presets;
  const presets: Record<string, PresetEntry> = {};

  if (rawPresets && typeof rawPresets === "object" && !Array.isArray(rawPresets)) {
    for (const [name, val] of Object.entries(rawPresets as Record<string, unknown>)) {
      const trimmed = name.trim().slice(0, MAX_NAME_LEN);
      if (!trimmed || !val || typeof val !== "object" || Array.isArray(val)) continue;
      const p = val as Record<string, unknown>;
      if (!Array.isArray(p.bands)) continue;

      // Minden ismeretlen mezőt megőrzünk a profilon
      const entry: PresetEntry = {
        ...p,
        bands: normalizeBandList(p.bands),
      };

      if (p.bandsR !== undefined) {
        if (Array.isArray(p.bandsR)) {
          entry.bandsR = normalizeBandList(p.bandsR);
        } else {
          delete entry.bandsR;
        }
      }

      if (p.preamp !== undefined) {
        entry.preamp = clampFinite(p.preamp, -36, 12, 0);
      }

      if (p.eqMode !== undefined) {
        entry.eqMode = normEqMode(p.eqMode);
      }

      if (p.delayLMs !== undefined) {
        const dL = Number(p.delayLMs);
        if (Number.isFinite(dL)) entry.delayLMs = Math.max(0, Math.min(50, dL));
        else delete entry.delayLMs;
      }

      if (p.delayRMs !== undefined) {
        const dR = Number(p.delayRMs);
        if (Number.isFinite(dR)) entry.delayRMs = Math.max(0, Math.min(50, dR));
        else delete entry.delayRMs;
      }

      if (p.ir !== undefined) {
        if (p.ir && typeof p.ir === "object" && !Array.isArray(p.ir)) {
          const irObj = p.ir as Record<string, unknown>;
          if (typeof irObj.id === "string" && irObj.id) {
            const cleanIr: PresetIrRef = { ...irObj, id: irObj.id };
            if (irObj.sr !== undefined) cleanIr.sr = clampFinite(irObj.sr, 8000, 768000, 48000);
            if (irObj.ch !== undefined) cleanIr.ch = clampInt(irObj.ch, 1, 8, 2);
            if (irObj.frames !== undefined) cleanIr.frames = clampInt(irObj.frames, 0, 10_000_000, 0);
            entry.ir = cleanIr;
          } else {
            delete entry.ir;
          }
        } else {
          delete entry.ir;
        }
      }

      presets[trimmed] = entry;
    }
  }

  const active =
    typeof rec.active === "string" && rec.active in presets ? rec.active : null;
  const version =
    typeof rec.version === "number" && Number.isFinite(rec.version) ? rec.version : 1;

  // Doc-szintű ismeretlen mezők megőrzése
  return {
    ...rec,
    version,
    active,
    presets,
  };
}

export function loadLocalPresetsDoc(): PresetsDoc {
  try {
    const raw = localStorage.getItem(STORAGE_PRESETS);
    if (!raw) return emptyPresetsDoc();
    return sanitizePresetsDoc(raw);
  } catch {
    return emptyPresetsDoc();
  }
}

export function persistLocalPresetsDoc(doc: PresetsDoc): void {
  try {
    localStorage.setItem(STORAGE_PRESETS, JSON.stringify(doc));
  } catch {
    // Tárhely korlát esetén figyelmen kívül hagyható (mint a 4.0 storePresetsLocal)
    try {
      localStorage.removeItem(STORAGE_PRESETS);
    } catch {}
  }
}

export function uniquePresetName(base: string, existing: Record<string, unknown>): string {
  const clean = base.trim().slice(0, 100) || "Profil";
  if (!(clean in existing)) return clean;
  for (let i = 2; i < 999; i++) {
    const cand = `${clean} (${i})`;
    if (!(cand in existing)) return cand;
  }
  return `${clean} (${Date.now()})`;
}

const APO_TYPE_MAP: Record<number, string> = {
  1: "PK",
  2: "HP",
  3: "HS",
  4: "LP",
  5: "LS",
  6: "NO",
  8: "AP",
  9: "BP",
};

/** Equalizer APO szöveges formátum előállítása */
export function buildApoExportText(opts: {
  preamp: number;
  bands: readonly EqBandPayload[];
  bandsR?: readonly EqBandPayload[];
  eqSplit?: boolean;
}): string {
  const lines: string[] = ["# Aqulify Equalizer APO Export"];
  if (Math.abs(opts.preamp) > 0.001) {
    lines.push(`Preamp: ${opts.preamp.toFixed(2)} dB`);
  }

  const emitBands = (list: readonly EqBandPayload[], startIdx: number) => {
    let idx = startIdx;
    for (const b of list) {
      if (b.type === 0) continue;
      const code = APO_TYPE_MAP[b.type] ?? "PK";
      lines.push(
        `Filter ${idx++}: ON ${code} Fc ${b.freq.toFixed(1)} Hz Gain ${b.gain.toFixed(2)} dB Q ${b.q.toFixed(3)}`
      );
    }
    return idx;
  };

  if (opts.eqSplit && opts.bandsR) {
    lines.push("Channel: L");
    const nextIdx = emitBands(opts.bands, 1);
    lines.push("Channel: R");
    emitBands(opts.bandsR, nextIdx);
  } else {
    lines.push("Channel: all");
    emitBands(opts.bands, 1);
  }
  return lines.join("\n") + "\n";
}

export function triggerTextDownload(filename: string, content: string): void {
  const blob = new Blob([content], { type: "text/plain;charset=utf-8" });
  const url = URL.createObjectURL(blob);
  const a = document.createElement("a");
  a.href = url;
  a.download = filename;
  document.body.appendChild(a);
  a.click();
  a.remove();
  window.setTimeout(() => URL.revokeObjectURL(url), 1000);
}
