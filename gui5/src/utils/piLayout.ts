/**
 * A Pi-nézet paraméterezhető elrendezése (a tulajdonos 1. döntése, 2026-12-21: „Legyen paraméterezhető…”).
 *
 * Előre megadott elrendezések + elemenként kapcsolható részek. A választás a böngésző tárában marad
 * (`aqulify_pi_layout`); hibás vagy hiányzó tartalomnál az alapérték („Teljes”, VU).
 *
 * A gép a Pi-nézet saját választása (VU · Orsós · Lemez); a stílus a közös analóg beállításból jön, így a későbbi
 * fotós gépek új stílusként, külön Pi-kód nélkül férnek be.
 */

export const PI_MACHINES = ["vu", "reel", "tt"] as const;
export type PiMachine = (typeof PI_MACHINES)[number];

export interface PiLayout {
  /** borítókép (bal kártya) */
  cover: boolean;
  /** cím és előadó */
  titles: boolean;
  /** állapotsor: kapcsolat · formátum */
  status: boolean;
  /** dBFS-érték a VU alatt */
  dbfs: boolean;
  /** vezérlősáv; ha ki van kapcsolva, egy érintésre jelenik meg */
  controls: boolean;
  machine: PiMachine;
}

export const PI_PRESETS = ["full", "machineControls", "machine"] as const;
export type PiPreset = (typeof PI_PRESETS)[number];
export type PiElement = "cover" | "titles" | "status" | "dbfs" | "controls";
export const PI_ELEMENTS: readonly PiElement[] = ["cover", "titles", "status", "dbfs", "controls"];

const PRESET_ELEMENTS: Record<PiPreset, Record<PiElement, boolean>> = {
  full: { cover: true, titles: true, status: true, dbfs: true, controls: true },
  machineControls: { cover: false, titles: true, status: true, dbfs: true, controls: true },
  machine: { cover: false, titles: false, status: false, dbfs: false, controls: false },
};

export const STORAGE_PI_LAYOUT = "aqulify_pi_layout";
export const DEFAULT_PI_LAYOUT: PiLayout = { ...PRESET_ELEMENTS.full, machine: "vu" };

export function isPiMachine(v: unknown): v is PiMachine {
  return typeof v === "string" && (PI_MACHINES as readonly string[]).includes(v);
}

/** Az elrendezés egy előre megadott elrendezés elemeire állítva (a gép marad). */
export function applyPreset(layout: PiLayout, preset: PiPreset): PiLayout {
  return { ...layout, ...PRESET_ELEMENTS[preset] };
}

/** Melyik előre megadott elrendezésnek felel meg pontosan; ha egyiknek sem: „custom”. */
export function presetOf(layout: PiLayout): PiPreset | "custom" {
  for (const p of PI_PRESETS) {
    const e = PRESET_ELEMENTS[p];
    if (PI_ELEMENTS.every((k) => layout[k] === e[k])) return p;
  }
  return "custom";
}

export function setElement(layout: PiLayout, el: PiElement, on: boolean): PiLayout {
  return { ...layout, [el]: on };
}

/** A következő / előző gép elhúzáshoz (körbe ér). */
export function stepMachine(m: PiMachine, dir: 1 | -1): PiMachine {
  const i = PI_MACHINES.indexOf(m);
  return PI_MACHINES[(i + dir + PI_MACHINES.length) % PI_MACHINES.length]!;
}

export function parsePiLayout(raw: string | null): PiLayout {
  const out: PiLayout = { ...DEFAULT_PI_LAYOUT };
  if (!raw) return out;
  try {
    const p: unknown = JSON.parse(raw);
    if (!p || typeof p !== "object") return out;
    const o = p as Record<string, unknown>;
    for (const k of PI_ELEMENTS) if (typeof o[k] === "boolean") out[k] = o[k] as boolean;
    if (isPiMachine(o.machine)) out.machine = o.machine;
  } catch {
    // hibás tartalom: alapérték
  }
  return out;
}

export function loadPiLayout(): PiLayout {
  try {
    return parsePiLayout(localStorage.getItem(STORAGE_PI_LAYOUT));
  } catch {
    return { ...DEFAULT_PI_LAYOUT };
  }
}

export function savePiLayout(layout: PiLayout): void {
  try {
    localStorage.setItem(STORAGE_PI_LAYOUT, JSON.stringify(layout));
  } catch {
    // tár nélkül csak a munkamenet idejére
  }
}
