/**
 * Profilok (presets) kezelése és APO export – kompatibilis a 4.0 presets.json szerkezetével.
 */
import type { EqBandPayload } from "@/ws/protocol";

export type PresetKind = "manual" | "autoeq" | "import" | "room" | "ir";

export interface PresetIrRef {
  id: string;
  name: string;
  sr: number;
  ch: number;
  frames: number;
}

export interface PresetEntry {
  kind: PresetKind;
  bands: EqBandPayload[];
  bandsR?: EqBandPayload[];
  eqSplit?: boolean;
  preamp: number;
  eqMode: number;
  ir?: PresetIrRef;
  created?: string;
  updated?: string;
  delayLMs?: number;
  delayRMs?: number;
}

export interface PresetsDoc {
  version: 1;
  active: string | null;
  presets: Record<string, PresetEntry>;
}

const STORAGE_PRESETS = "aether_presets";
const MAX_NAME_LEN = 120;

export function emptyPresetsDoc(): PresetsDoc {
  return { version: 1, active: null, presets: {} };
}

export function bandsSignature(bands: readonly EqBandPayload[]): string {
  return bands
    .map(
      (b) =>
        `${b.type},${b.mode},${b.slope},${b.freq.toFixed(1)},${b.gain.toFixed(2)},${b.q.toFixed(3)},${b.width.toFixed(2)}`
    )
    .join(";");
}

export function sanitizePresetsDoc(raw: unknown): PresetsDoc {
  let obj: unknown = raw;
  if (typeof raw === "string") {
    try {
      obj = JSON.parse(raw);
    } catch {
      return emptyPresetsDoc();
    }
  }
  if (!obj || typeof obj !== "object") return emptyPresetsDoc();
  const rec = obj as Record<string, unknown>;
  const rawPresets = rec.presets;
  const presets: Record<string, PresetEntry> = {};

  if (rawPresets && typeof rawPresets === "object") {
    for (const [name, val] of Object.entries(rawPresets as Record<string, unknown>)) {
      const trimmed = name.trim().slice(0, MAX_NAME_LEN);
      if (!trimmed || !val || typeof val !== "object") continue;
      const p = val as Record<string, unknown>;
      if (!Array.isArray(p.bands)) continue;
      const bands: EqBandPayload[] = p.bands
        .filter((b): b is Record<string, unknown> => Boolean(b && typeof b === "object"))
        .slice(0, 32)
        .map((b) => ({
          type: Number(b.type ?? 1),
          mode: Number(b.mode ?? 0),
          slope: Number(b.slope ?? 0),
          freq: Number(b.freq ?? 1000),
          gain: Number(b.gain ?? 0),
          q: Number(b.q ?? 1.0),
          width: Number(b.width ?? 4.0),
        }));
      const kindRaw = String(p.kind ?? "manual");
      const kind: PresetKind =
        kindRaw === "autoeq" || kindRaw === "import" || kindRaw === "room" || kindRaw === "ir"
          ? kindRaw
          : "manual";
      const entry: PresetEntry = {
        kind,
        bands,
        preamp: Number.isFinite(Number(p.preamp)) ? Number(p.preamp) : 0,
        eqMode: Number.isFinite(Number(p.eqMode)) ? Number(p.eqMode) : 0,
        created: typeof p.created === "string" ? p.created : undefined,
        updated: typeof p.updated === "string" ? p.updated : undefined,
      };
      if (p.eqSplit && Array.isArray(p.bandsR)) {
        entry.eqSplit = true;
        entry.bandsR = p.bandsR
          .filter((b): b is Record<string, unknown> => Boolean(b && typeof b === "object"))
          .slice(0, 32)
          .map((b) => ({
            type: Number(b.type ?? 1),
            mode: Number(b.mode ?? 0),
            slope: Number(b.slope ?? 0),
            freq: Number(b.freq ?? 1000),
            gain: Number(b.gain ?? 0),
            q: Number(b.q ?? 1.0),
            width: Number(b.width ?? 4.0),
          }));
      }
      if (p.ir && typeof p.ir === "object") {
        const ir = p.ir as Record<string, unknown>;
        if (typeof ir.id === "string" && ir.id) {
          entry.ir = {
            id: ir.id,
            name: typeof ir.name === "string" ? ir.name : ir.id,
            sr: Number(ir.sr ?? 48000),
            ch: Number(ir.ch ?? 2),
            frames: Number(ir.frames ?? 0),
          };
        }
      }
      presets[trimmed] = entry;
    }
  }

  const active =
    typeof rec.active === "string" && rec.active in presets ? rec.active : null;
  return { version: 1, active, presets };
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
    // Tárhely korlát esetén figyelmen kívül hagyható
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
