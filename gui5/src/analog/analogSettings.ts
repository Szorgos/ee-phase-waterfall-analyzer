/**
 * Analóg fül: a gép- és a stílusválasztás mentése (gépenként külön stílus), a vízesés beállításaihoz hasonlóan
 * a böngésző tárában. A tár hiánya vagy hibás tartalma esetén az alapértéket adja.
 */

export const ANALOG_MACHINES = ["reel", "tt", "vu"] as const;
export type AnalogMachine = (typeof ANALOG_MACHINES)[number];

export const ANALOG_STYLES = ["metal", "wood", "line"] as const;
export type AnalogStyle = (typeof ANALOG_STYLES)[number];

export type AnalogStyleMap = Record<AnalogMachine, AnalogStyle>;

export const STORAGE_ANALOG_MACHINE = "aqulify_analog_machine";
export const STORAGE_ANALOG_STYLES = "aqulify_analog_styles";

export const DEFAULT_ANALOG_MACHINE: AnalogMachine = "reel";
export const DEFAULT_ANALOG_STYLES: AnalogStyleMap = { reel: "metal", tt: "metal", vu: "metal" };

export function isAnalogMachine(v: unknown): v is AnalogMachine {
  return typeof v === "string" && (ANALOG_MACHINES as readonly string[]).includes(v);
}

export function isAnalogStyle(v: unknown): v is AnalogStyle {
  return typeof v === "string" && (ANALOG_STYLES as readonly string[]).includes(v);
}

export function loadAnalogMachine(): AnalogMachine {
  try {
    const v = localStorage.getItem(STORAGE_ANALOG_MACHINE);
    if (isAnalogMachine(v)) return v;
  } catch {
    // tár nélkül az alapérték
  }
  return DEFAULT_ANALOG_MACHINE;
}

export function loadAnalogStyles(): AnalogStyleMap {
  const out: AnalogStyleMap = { ...DEFAULT_ANALOG_STYLES };
  try {
    const raw = localStorage.getItem(STORAGE_ANALOG_STYLES);
    if (!raw) return out;
    const parsed: unknown = JSON.parse(raw);
    if (parsed && typeof parsed === "object") {
      for (const m of ANALOG_MACHINES) {
        const v = (parsed as Record<string, unknown>)[m];
        if (isAnalogStyle(v)) out[m] = v;
      }
    }
  } catch {
    // hibás tartalom: alapérték
  }
  return out;
}

export function saveAnalogMachine(m: AnalogMachine): void {
  try {
    localStorage.setItem(STORAGE_ANALOG_MACHINE, m);
  } catch {
    // tár nélkül csak a munkamenet idejére
  }
}

export function saveAnalogStyles(styles: AnalogStyleMap): void {
  try {
    localStorage.setItem(STORAGE_ANALOG_STYLES, JSON.stringify(styles));
  } catch {
    // tár nélkül csak a munkamenet idejére
  }
}
