/**
 * Analóg fül: a gép- és a stílusválasztás mentése (gépenként külön stílus), a vízesés beállításaihoz hasonlóan
 * a böngésző tárában. A tár hiánya vagy hibás tartalma esetén az alapértéket adja.
 */
import { DEFAULT_VU_REF_DBFS, isVuRef, type VuRefDbfs } from "./analogMath";

export const ANALOG_MACHINES = ["reel", "tt", "vu", "led"] as const;
export type AnalogMachine = (typeof ANALOG_MACHINES)[number];

/** A klasszikus három stílus (orsós magnó, lemezjátszó és a VU régi stílusai). */
export const ANALOG_STYLES = ["metal", "wood", "line"] as const;
/** A VU-mérő stíluskészlete: az új „Tömör kártya” alapértelmezett + a régi három. */
export const VU_STYLES = ["card", "metal", "wood", "line"] as const;
export const ALL_ANALOG_STYLES = VU_STYLES;
export type AnalogStyle = (typeof ALL_ANALOG_STYLES)[number];

export type AnalogStyleMap = Record<AnalogMachine, AnalogStyle>;

export const STORAGE_ANALOG_MACHINE = "aqulify_analog_machine";
export const STORAGE_ANALOG_STYLES = "aqulify_analog_styles";

export const DEFAULT_ANALOG_MACHINE: AnalogMachine = "reel";
export const DEFAULT_ANALOG_STYLES: AnalogStyleMap = { reel: "metal", tt: "metal", vu: "card", led: "card" };

/** Az adott géphez választható megjelenések (a LED-sáv csak a Tömör kártya megjelenésben létezik). */
export function stylesForMachine(machine: AnalogMachine): readonly AnalogStyle[] {
  if (machine === "vu") return VU_STYLES;
  if (machine === "led") return [];
  return ANALOG_STYLES;
}

export function isAnalogMachine(v: unknown): v is AnalogMachine {
  return typeof v === "string" && (ANALOG_MACHINES as readonly string[]).includes(v);
}

export function isAnalogStyle(v: unknown): v is AnalogStyle {
  return typeof v === "string" && (ALL_ANALOG_STYLES as readonly string[]).includes(v);
}

export function isAnalogStyleForMachine(machine: AnalogMachine, v: unknown): v is AnalogStyle {
  if (machine === "led") return v === "card";
  return typeof v === "string" && (stylesForMachine(machine) as readonly string[]).includes(v);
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
        if (isAnalogStyleForMachine(m, v)) out[m] = v;
      }
    }
  } catch {
    // hibás tartalom: alapérték
  }
  return out;
}

/** A VU-referencia (0 VU = … dBFS RMS) tárkulcsa; hiányzó vagy nem támogatott értékre az alapérték. */
export const STORAGE_VU_REF = "aqulify_vu_ref";

export function loadVuRef(): VuRefDbfs {
  try {
    const raw = localStorage.getItem(STORAGE_VU_REF);
    if (raw !== null && raw.trim() !== "") {
      const n = Number(raw);
      if (isVuRef(n)) return n;
    }
  } catch {
    // tár nélkül az alapérték
  }
  return DEFAULT_VU_REF_DBFS;
}

export function saveVuRef(ref: VuRefDbfs): void {
  try {
    localStorage.setItem(STORAGE_VU_REF, String(ref));
  } catch {
    // tár nélkül csak a munkamenet idejére
  }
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
