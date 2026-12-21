/**
 * Analóg fül: a gép- és a stílusválasztás mentése (gépenként külön stílus), a vízesés beállításaihoz hasonlóan
 * a böngésző tárában. A tár hiánya vagy hibás tartalma esetén az alapértéket adja.
 */
import { DEFAULT_VU_REF_DBFS, isVuRef, type VuRefDbfs } from "./analogMath";

export const ANALOG_MACHINES = ["reel", "tt", "vu", "led"] as const;
export type AnalogMachine = (typeof ANALOG_MACHINES)[number];

/** A rajzolt (vektoros) stílusok: orsós magnó, lemezjátszó és a VU régi stílusai. */
export const DRAWN_ANALOG_STYLES = ["metal", "wood", "line"] as const;
/** A VU-mérő rajzolt stílusai: az új „Tömör kártya” alapértelmezett + a régi három. */
export const DRAWN_VU_STYLES = ["card", "metal", "wood", "line"] as const;

/**
 * „Fotó – élő”: fotóalaplapra épülő megjelenés. Gépenként csak akkor választható, ha az adott gép fotókomponense
 * kész (lásd `PHOTO_READY_MACHINES`).
 */
export const PHOTO_STYLE = "photo" as const;

/** Az orsós magnó és a lemezjátszó teljes stíluskészlete (a `photo` kapuzott). */
export const ANALOG_STYLES = [...DRAWN_ANALOG_STYLES, PHOTO_STYLE] as const;
/** A VU-mérő teljes stíluskészlete (a `photo` kapuzott). */
export const VU_STYLES = [...DRAWN_VU_STYLES, PHOTO_STYLE] as const;
export const ALL_ANALOG_STYLES = VU_STYLES;
export type AnalogStyle = (typeof ALL_ANALOG_STYLES)[number];

export type AnalogStyleMap = Record<AnalogMachine, AnalogStyle>;

/** Azok a gépek, amelyeknek lehet fotós megjelenése (a LED-sávnak nincs). */
export type PhotoMachine = Exclude<AnalogMachine, "led">;

/**
 * Gépenkénti elérhetőségi lista: azok a gépek, amelyeknek a „Fotó – élő” komponense kész és be van kötve az
 * `AnalogStage`-be. Ami nincs a listán, annál a `photo` gomb nem jelenik meg, és a mentett `photo` beállítás az
 * alapstílusra esik vissza (nincs üres keret). A lista lépésenként bővül: F4 orsós magnó (`reel`), F6 VU (`vu`),
 * F5 lemezjátszó (`tt`).
 */
export const PHOTO_READY_MACHINES: readonly PhotoMachine[] = ["reel", "tt", "vu"];

export const STORAGE_ANALOG_MACHINE = "aqulify_analog_machine";
export const STORAGE_ANALOG_STYLES = "aqulify_analog_styles";

export const DEFAULT_ANALOG_MACHINE: AnalogMachine = "reel";
export const DEFAULT_ANALOG_STYLES: AnalogStyleMap = { reel: "metal", tt: "metal", vu: "card", led: "card" };

/** Kész-e az adott gép „Fotó – élő” komponense. */
export function isPhotoReady(machine: AnalogMachine, ready: readonly PhotoMachine[] = PHOTO_READY_MACHINES): boolean {
  return machine !== "led" && (ready as readonly AnalogMachine[]).includes(machine);
}

/**
 * Az adott géphez választható megjelenések (a LED-sáv csak a Tömör kártya megjelenésben létezik). A `photo` csak
 * akkor szerepel, ha a gép fotókomponense kész (`ready`, alapból `PHOTO_READY_MACHINES`).
 */
export function stylesForMachine(
  machine: AnalogMachine,
  ready: readonly PhotoMachine[] = PHOTO_READY_MACHINES
): readonly AnalogStyle[] {
  if (machine === "led") return [];
  const all: readonly AnalogStyle[] = machine === "vu" ? VU_STYLES : ANALOG_STYLES;
  return isPhotoReady(machine, ready) ? all : all.filter((s) => s !== PHOTO_STYLE);
}

export function isAnalogMachine(v: unknown): v is AnalogMachine {
  return typeof v === "string" && (ANALOG_MACHINES as readonly string[]).includes(v);
}

export function isAnalogStyle(v: unknown): v is AnalogStyle {
  return typeof v === "string" && (ALL_ANALOG_STYLES as readonly string[]).includes(v);
}

export function isAnalogStyleForMachine(
  machine: AnalogMachine,
  v: unknown,
  ready: readonly PhotoMachine[] = PHOTO_READY_MACHINES
): v is AnalogStyle {
  if (machine === "led") return v === "card";
  return typeof v === "string" && (stylesForMachine(machine, ready) as readonly string[]).includes(v);
}

/**
 * A géphez ténylegesen kirajzolható stílus: a választható érték változatlanul, minden más (ismeretlen érték, vagy
 * `photo` olyan gépnél, amelynek még nincs kész fotókomponense) a gép alapstílusa (`metal`, VU-nál `card`).
 */
export function resolveAnalogStyle(
  machine: AnalogMachine,
  v: unknown,
  ready: readonly PhotoMachine[] = PHOTO_READY_MACHINES
): AnalogStyle {
  return isAnalogStyleForMachine(machine, v, ready) ? v : DEFAULT_ANALOG_STYLES[machine];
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

/**
 * A mentett gépenkénti stílusok. Ismeretlen érték, illetve `photo` olyan gépnél, amelynek még nincs kész
 * fotókomponense, a gép alapstílusára esik vissza.
 */
export function loadAnalogStyles(ready: readonly PhotoMachine[] = PHOTO_READY_MACHINES): AnalogStyleMap {
  const out: AnalogStyleMap = { ...DEFAULT_ANALOG_STYLES };
  try {
    const raw = localStorage.getItem(STORAGE_ANALOG_STYLES);
    if (!raw) return out;
    const parsed: unknown = JSON.parse(raw);
    if (parsed && typeof parsed === "object") {
      for (const m of ANALOG_MACHINES) {
        out[m] = resolveAnalogStyle(m, (parsed as Record<string, unknown>)[m], ready);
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
