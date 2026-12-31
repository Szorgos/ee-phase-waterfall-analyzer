/**
 * Az EQ-vászon célsáv-rétegének állapota (J4, J4b; kizárólag felületi, WS-üzenetet soha nem küld).
 * - Beállítások mentése: `localStorage` `aqulify_eq_targets`.
 * - Saját fejhallgató mentése (7. elem): `localStorage` `aqulify_hp_own` (`{ name, path, source }`),
 *   a görbét a `hpCurveCache` adja; ha nincs a gyorsítótárban, csak felhasználói kattintásra tölt le.
 */
import { create } from "zustand";
import { MAX_TARGET_BANDS, type OverlayVisibility } from "@/dsp/eqTargetOverlay";
import type { AutoEqCurveSet } from "@/dsp/autoEqCurves";
import { targetKindOfId } from "@/dsp/profileTarget";
import type { TargetCurveDoc } from "@/dsp/targetLibrary";
import type { FrCurve } from "@/dsp/headphoneTarget";
import {
  classifyLoadError,
  loadAutoEqMeasurement,
  loadAutoEqTarget,
  measurementCacheKey,
  readCachedCurve,
  targetCacheKey,
} from "@/dsp/hpCurveCache";
import {
  AUTOEQ_TARGET_NAMES,
  isFileTargetName,
  type AutoEqTargetName,
  type IndexItemLike,
} from "@/dsp/rigMap";
import type { TargetNormOption, TolerancePreset } from "@/dsp/targetBand";

/** A célgörbe hozzáadott dőlésének alapértéke (dB/oktáv). */
export const DEFAULT_TARGET_TILT = 0;

export const EQ_TARGETS_STORAGE_KEY = "aqulify_eq_targets";
export const OWN_HEADPHONE_STORAGE_KEY = "aqulify_hp_own";

/** Általános AutoEq kutatási célgörbék (kattintásra töltődnek le, „Forrás: AutoEq”). */
export const RESEARCH_HP_TARGETS: readonly AutoEqTargetName[] = [
  "Harman over-ear 2018",
  "Harman over-ear 2018 without bass",
  "Diffuse field ISO 11904-1",
  "Diffuse field GRAS KEMAR",
  "Diffuse field 5128",
  "Diffuse field 5128 -1dB per octave",
];

export const RESEARCH_IEM_TARGETS: readonly AutoEqTargetName[] = [
  "Harman in-ear 2019",
  "Harman in-ear 2019 without bass",
  "AutoEq in-ear",
  "Diffuse field ISO 11904-1",
  "Diffuse field GRAS KEMAR",
  "Diffuse field 5128",
];

export type TargetSlots = [string | null, string | null, string | null];

interface PersistedEqTargets {
  v: 1;
  slots: TargetSlots;
  activeSlot: number;
  showAllKinds: boolean;
  tolerance: TolerancePreset;
  norm: TargetNormOption;
  tiltDbPerOct: number;
  /** A grafikon fölötti kapcsolók. */
  visibility: OverlayVisibility;
  /** Fejhallgató-mérés mellett az EQ görbéje és a sávpöttyök is látszanak-e (alapból csak az eredmény). */
  showEqWithMeasurement: boolean;
  diffStyle: DiffStyle;
  /** A fejhallgató mérése (és ami belőle számolódik) simítva vagy részletesen. */
  smoothed: boolean;
}

export type DiffStyle = "line" | "band";

const VALID_TOLERANCES: readonly TolerancePreset[] = ["tight", "normal", "wide"];
const VALID_NORMS: readonly TargetNormOption[] = ["band", "1k", "500"];

function clamp(v: number, lo: number, hi: number): number {
  return Math.min(hi, Math.max(lo, v));
}

function getStorage(): Storage | null {
  try {
    return typeof localStorage !== "undefined" ? localStorage : null;
  } catch {
    return null;
  }
}

function sanitizeSlots(raw: unknown): TargetSlots {
  const out: TargetSlots = [null, null, null];
  if (!Array.isArray(raw)) return out;
  const seen = new Set<string>();
  for (let i = 0; i < MAX_TARGET_BANDS && i < raw.length; i++) {
    const v = raw[i];
    if (typeof v === "string" && v.length > 0 && !seen.has(v)) {
      out[i] = v;
      seen.add(v);
    }
  }
  return out;
}

function readPersistedTargets(): Omit<PersistedEqTargets, "v"> {
  const defaults: Omit<PersistedEqTargets, "v"> = {
    slots: [null, null, null],
    activeSlot: 0,
    showAllKinds: false,
    tolerance: "normal",
    norm: "band",
    tiltDbPerOct: DEFAULT_TARGET_TILT,
    visibility: { measured: true, target: true, expected: true, diff: false },
    showEqWithMeasurement: false,
    diffStyle: "line",
    smoothed: true,
  };
  const st = getStorage();
  if (!st) return defaults;
  try {
    const raw = st.getItem(EQ_TARGETS_STORAGE_KEY);
    if (!raw) return defaults;
    const obj = JSON.parse(raw) as Partial<PersistedEqTargets> | null;
    if (!obj || typeof obj !== "object") return defaults;
    const slots = sanitizeSlots(obj.slots);
    const activeSlot =
      typeof obj.activeSlot === "number" && Number.isInteger(obj.activeSlot)
        ? clamp(obj.activeSlot, 0, MAX_TARGET_BANDS - 1)
        : 0;
    const tolerance = VALID_TOLERANCES.includes(obj.tolerance as TolerancePreset)
      ? (obj.tolerance as TolerancePreset)
      : "normal";
    const norm = VALID_NORMS.includes(obj.norm as TargetNormOption)
      ? (obj.norm as TargetNormOption)
      : "band";
    const tiltDbPerOct =
      typeof obj.tiltDbPerOct === "number" && Number.isFinite(obj.tiltDbPerOct)
        ? Math.round(clamp(obj.tiltDbPerOct, -3, 3) * 10) / 10
        : 0;
    return {
      slots,
      activeSlot,
      showAllKinds: Boolean(obj.showAllKinds),
      tolerance,
      norm,
      tiltDbPerOct,
      visibility: {
        measured: obj.visibility?.measured !== false,
        target: obj.visibility?.target !== false,
        expected: obj.visibility?.expected !== false,
        diff: obj.visibility?.diff === true,
      },
      showEqWithMeasurement: obj.showEqWithMeasurement === true,
      diffStyle: obj.diffStyle === "band" ? "band" : "line",
      smoothed: obj.smoothed !== false,
    };
  } catch {
    return defaults;
  }
}

function writePersistedTargets(data: Omit<PersistedEqTargets, "v">): void {
  const st = getStorage();
  if (!st) return;
  try {
    const payload: PersistedEqTargets = { v: 1, ...data };
    st.setItem(EQ_TARGETS_STORAGE_KEY, JSON.stringify(payload));
  } catch {
    // Ha a tár megtelt, a memóriabeli állapot ettől még működik
  }
}

function readOwnHeadphone(): IndexItemLike | null {
  const st = getStorage();
  if (!st) return null;
  try {
    const raw = st.getItem(OWN_HEADPHONE_STORAGE_KEY);
    if (!raw) return null;
    const o = JSON.parse(raw) as Partial<IndexItemLike> | null;
    if (
      !o ||
      typeof o.name !== "string" ||
      typeof o.path !== "string" ||
      typeof o.source !== "string" ||
      !o.name ||
      !o.path
    ) {
      return null;
    }
    return { name: o.name, path: o.path, source: o.source };
  } catch {
    return null;
  }
}

function writeOwnHeadphone(item: IndexItemLike | null): void {
  const st = getStorage();
  if (!st) return;
  try {
    if (!item) st.removeItem(OWN_HEADPHONE_STORAGE_KEY);
    else st.setItem(OWN_HEADPHONE_STORAGE_KEY, JSON.stringify(item));
  } catch {
    // Figyelmen kívül hagyható
  }
}

/** A gyorsítótárban már meglévő AutoEq-célok kiolvasása (hálózat nélkül). */
function readCachedRemoteTargets(slots: readonly (string | null)[]): Record<string, FrCurve> {
  const out: Record<string, FrCurve> = {};
  for (const id of slots) {
    if (!id || !id.startsWith("autoeq:")) continue;
    const name = id.slice("autoeq:".length);
    if (!AUTOEQ_TARGET_NAMES.includes(name as AutoEqTargetName) && !isFileTargetName(name)) continue;
    const cached = readCachedCurve(targetCacheKey(name));
    if (cached) out[name] = cached.curve;
  }
  return out;
}

/** Opcionális visszahívás J1 auto-fithez (a `dspStore` regisztrálja, körkörös import nélkül). */
let onOverlayVisualChange: (() => void) | null = null;

export function registerTargetOverlayChangeHook(fn: () => void): void {
  onOverlayVisualChange = fn;
}

function notifyVisualChange(): void {
  onOverlayVisualChange?.();
}

export interface TargetOverlayState {
  slots: TargetSlots;
  activeSlot: number;
  showAllKinds: boolean;
  tolerance: TolerancePreset;
  norm: TargetNormOption;
  tiltDbPerOct: number;
  visibility: OverlayVisibility;
  showEqWithMeasurement: boolean;
  diffStyle: DiffStyle;
  smoothed: boolean;
  /** A grafikon mérésének fejhallgatója: az aktív profilé; aktív profil nélkül a legutóbb betöltött. */
  ownHeadphone: IndexItemLike | null;
  /** A legutóbb betöltött fejhallgató (`aqulify_hp_own`): mérés nélküli profilhoz a „Cél” menüben felvehető. */
  lastHeadphone: IndexItemLike | null;
  /** A saját fejhallgató mért görbéje (a gyorsítótárból vagy kattintásos letöltésből). */
  ownHpCurve: FrCurve | null;
  ownHpLoading: boolean;
  ownHpError: string | null;
  /** Betöltött AutoEq kutatási célgörbék (név → görbe). */
  remoteCurves: Record<string, FrCurve>;
  remoteLoading: Record<string, boolean>;
  remoteErrors: Record<string, string | null>;

  setSlotTarget: (slot: 0 | 1 | 2, targetId: string | null) => void;
  /** Hozzáad egy célt az első szabad helyre; ha mind a 3 tele van vagy már bent van, `false`. */
  addTarget: (targetId: string) => boolean;
  setActiveSlot: (slot: number) => void;
  setShowAllKinds: (v: boolean) => void;
  setTolerance: (v: TolerancePreset) => void;
  setNorm: (v: TargetNormOption) => void;
  setTiltDbPerOct: (v: number) => void;
  clearTargets: () => void;
  /**
   * A profil céljainak átvétele profilváltáskor (G3d): az első hely lesz az aktív. Letöltést nem indít; a letölthető
   * kutatási cél görbéje csak akkor jelenik meg, ha már a gyorsítótárban van (letöltés csak kattintásra).
   */
  applyProfileSlots: (slots: TargetSlots) => void;
  setVisibility: (patch: Partial<OverlayVisibility>) => void;
  setShowEqWithMeasurement: (v: boolean) => void;
  setDiffStyle: (v: DiffStyle) => void;
  setSmoothed: (v: boolean) => void;
  setOwnHeadphone: (item: IndexItemLike | null, curve?: FrCurve | null) => void;
  /** A legutóbb betöltött fejhallgató megjegyzése úgy, hogy a grafikon az aktív profil mérését mutatja tovább. */
  rememberHeadphone: (item: IndexItemLike) => void;
  /** Az aktív profil mérése kerül a grafikonra (null: a profilnak nincs). Letöltést nem indít. */
  applyProfileMeasurement: (item: IndexItemLike | null) => void;
  /** Kattintásra indult letöltés kezdete és vége; csak akkor hat, ha még ez a mérés van a grafikonon. */
  curvesLoading: (item: IndexItemLike) => void;
  acceptCurves: (item: IndexItemLike, curves: AutoEqCurveSet) => void;
  refreshOwnHpFromCache: () => void;
  /** Csak felhasználói kattintásra hívandó: letölti a saját fejhallgató mérését, ha nincs a gyorsítótárban. */
  loadOwnHeadphoneMeasurement: () => Promise<boolean>;
  /** Csak felhasználói kattintásra hívandó: letölti a kiválasztott AutoEq kutatási célgörbét. */
  loadResearchTarget: (name: AutoEqTargetName) => Promise<boolean>;
  hydrateFromStorage: () => void;
  resetForTests: () => void;
}

function buildInitialState() {
  const persisted = readPersistedTargets();
  const ownHeadphone = readOwnHeadphone();
  const ownCached = ownHeadphone ? readCachedCurve(measurementCacheKey(ownHeadphone)) : null;
  return {
    ...persisted,
    ownHeadphone,
    lastHeadphone: ownHeadphone,
    ownHpCurve: ownCached ? ownCached.curve : null,
    ownHpLoading: false,
    ownHpError: null as string | null,
    remoteCurves: readCachedRemoteTargets(persisted.slots),
    remoteLoading: {} as Record<string, boolean>,
    remoteErrors: {} as Record<string, string | null>,
  };
}

export const useTargetOverlayStore = create<TargetOverlayState>((set, get) => {
  const persist = () => {
    const s = get();
    writePersistedTargets({
      slots: s.slots,
      activeSlot: s.activeSlot,
      showAllKinds: s.showAllKinds,
      tolerance: s.tolerance,
      norm: s.norm,
      tiltDbPerOct: s.tiltDbPerOct,
      visibility: s.visibility,
      showEqWithMeasurement: s.showEqWithMeasurement,
      diffStyle: s.diffStyle,
      smoothed: s.smoothed,
    });
  };

  return {
    ...buildInitialState(),

    setSlotTarget: (slot, targetId) => {
      if (slot < 0 || slot >= MAX_TARGET_BANDS) return;
      const clean = targetId && targetId.trim().length > 0 ? targetId.trim() : null;
      const prev = get();
      const next: TargetSlots = [...prev.slots] as TargetSlots;

      // Duplikáció elkerülése: ha más slotban már szerepel ugyanez, onnan kivesszük
      if (clean) {
        for (let i = 0; i < MAX_TARGET_BANDS; i++) {
          if (i !== slot && next[i] === clean) next[i] = null;
        }
      }
      next[slot] = clean;

      let nextActive = prev.activeSlot;
      if (clean && !prev.slots.some(Boolean)) {
        // Elsőként felvett cél automatikusan aktív
        nextActive = slot;
      } else if (!next[nextActive]) {
        const firstFilled = next.findIndex(Boolean);
        nextActive = firstFilled >= 0 ? firstFilled : 0;
      }

      set({ slots: next, activeSlot: nextActive });
      persist();

      // Ha AutoEq kutatási célt választott a felhasználó, betöltjük gyorsítótárból vagy kattintásra letöltjük
      if (clean && clean.startsWith("autoeq:")) {
        const name = clean.slice("autoeq:".length) as AutoEqTargetName;
        if (AUTOEQ_TARGET_NAMES.includes(name) && !get().remoteCurves[name]) {
          void get().loadResearchTarget(name);
        }
      }
      notifyVisualChange();
    },

    addTarget: (targetId) => {
      const clean = targetId.trim();
      if (!clean) return false;
      const s = get();
      if (s.slots.includes(clean)) return false;
      const freeIdx = s.slots.findIndex((x) => !x);
      if (freeIdx < 0) return false;
      s.setSlotTarget(freeIdx as 0 | 1 | 2, clean);
      return true;
    },

    setActiveSlot: (slot) => {
      const idx = clamp(Math.floor(slot), 0, MAX_TARGET_BANDS - 1);
      if (!get().slots[idx]) return;
      set({ activeSlot: idx });
      persist();
      notifyVisualChange();
    },

    setShowAllKinds: (v) => {
      set({ showAllKinds: Boolean(v) });
      persist();
    },

    setTolerance: (v) => {
      if (!VALID_TOLERANCES.includes(v)) return;
      set({ tolerance: v });
      persist();
      notifyVisualChange();
    },

    setNorm: (v) => {
      if (!VALID_NORMS.includes(v)) return;
      set({ norm: v });
      persist();
      notifyVisualChange();
    },

    setTiltDbPerOct: (v) => {
      if (!Number.isFinite(v)) return;
      const rounded = Math.round(clamp(v, -3, 3) * 10) / 10;
      set({ tiltDbPerOct: rounded });
      persist();
      notifyVisualChange();
    },

    clearTargets: () => {
      set({ slots: [null, null, null], activeSlot: 0 });
      persist();
      notifyVisualChange();
    },

    applyProfileSlots: (slots) => {
      const next = sanitizeSlots(slots);
      const prev = get();
      if (next.every((v, i) => v === prev.slots[i]) && (prev.activeSlot === 0 || !next[0])) return;
      set({
        slots: next,
        activeSlot: 0,
        remoteCurves: { ...prev.remoteCurves, ...readCachedRemoteTargets(next) },
      });
      persist();
      notifyVisualChange();
    },

    setVisibility: (patch) => {
      set({ visibility: { ...get().visibility, ...patch } });
      persist();
      notifyVisualChange();
    },

    setShowEqWithMeasurement: (v) => {
      set({ showEqWithMeasurement: v });
      persist();
      notifyVisualChange();
    },

    setDiffStyle: (v) => {
      set({ diffStyle: v });
      persist();
      notifyVisualChange();
    },

    setSmoothed: (v) => {
      set({ smoothed: v });
      persist();
      notifyVisualChange();
    },

    rememberHeadphone: (item) => {
      writeOwnHeadphone(item);
      set({ lastHeadphone: item });
    },

    applyProfileMeasurement: (item) => {
      const prev = get();
      const same = item !== null && prev.ownHeadphone?.path === item.path;
      if (same || (!item && !prev.ownHeadphone)) return;
      if (item) writeOwnHeadphone(item);
      set({
        ownHeadphone: item,
        lastHeadphone: item ?? prev.lastHeadphone,
        ownHpCurve: item ? (readCachedCurve(measurementCacheKey(item))?.curve ?? null) : null,
        ownHpLoading: false,
        ownHpError: null,
      });
      notifyVisualChange();
    },

    curvesLoading: (item) => {
      if (get().ownHeadphone?.path === item.path) set({ ownHpLoading: true, ownHpError: null });
    },

    acceptCurves: (item, curves) => {
      const { targetName, targetCurve } = curves;
      if (targetName && targetCurve) {
        set((s) => ({
          remoteCurves: { ...s.remoteCurves, [targetName]: targetCurve },
          remoteErrors: { ...s.remoteErrors, [targetName]: null },
        }));
      }
      if (get().ownHeadphone?.path === item.path) {
        set((s) => ({
          ownHpCurve: curves.measurement ?? s.ownHpCurve,
          ownHpLoading: false,
          ownHpError: curves.measurementError?.kind ?? null,
        }));
      }
      notifyVisualChange();
    },

    setOwnHeadphone: (item, curve) => {
      writeOwnHeadphone(item);
      set({ lastHeadphone: item });
      if (!item) {
        set({ ownHeadphone: null, ownHpCurve: null, ownHpLoading: false, ownHpError: null });
        notifyVisualChange();
        return;
      }
      let nextCurve = curve ?? null;
      if (!nextCurve) {
        const cached = readCachedCurve(measurementCacheKey(item));
        nextCurve = cached ? cached.curve : null;
      }
      set({ ownHeadphone: item, ownHpCurve: nextCurve, ownHpLoading: false, ownHpError: null });
      notifyVisualChange();
    },

    refreshOwnHpFromCache: () => {
      const item = get().ownHeadphone ?? readOwnHeadphone();
      if (!item) {
        set({ ownHeadphone: null, ownHpCurve: null });
        return;
      }
      const cached = readCachedCurve(measurementCacheKey(item));
      set({ ownHeadphone: item, ownHpCurve: cached ? cached.curve : null });
    },

    loadOwnHeadphoneMeasurement: async () => {
      const item = get().ownHeadphone;
      if (!item) return false;
      set({ ownHpLoading: true, ownHpError: null });
      try {
        const res = await loadAutoEqMeasurement(item);
        set({ ownHpCurve: res.curve, ownHpLoading: false, ownHpError: null });
        notifyVisualChange();
        return true;
      } catch (e: unknown) {
        const info = classifyLoadError(e);
        set({ ownHpLoading: false, ownHpError: info.kind });
        return false;
      }
    },

    loadResearchTarget: async (name) => {
      const cached = readCachedCurve(targetCacheKey(name));
      if (cached) {
        set((prev) => ({
          remoteCurves: { ...prev.remoteCurves, [name]: cached.curve },
          remoteLoading: { ...prev.remoteLoading, [name]: false },
          remoteErrors: { ...prev.remoteErrors, [name]: null },
        }));
        notifyVisualChange();
        return true;
      }
      set((prev) => ({
        remoteLoading: { ...prev.remoteLoading, [name]: true },
        remoteErrors: { ...prev.remoteErrors, [name]: null },
      }));
      try {
        const res = await loadAutoEqTarget(name);
        set((prev) => ({
          remoteCurves: { ...prev.remoteCurves, [name]: res.curve },
          remoteLoading: { ...prev.remoteLoading, [name]: false },
          remoteErrors: { ...prev.remoteErrors, [name]: null },
        }));
        notifyVisualChange();
        return true;
      } catch (e: unknown) {
        const info = classifyLoadError(e);
        set((prev) => ({
          remoteLoading: { ...prev.remoteLoading, [name]: false },
          remoteErrors: { ...prev.remoteErrors, [name]: info.kind },
        }));
        return false;
      }
    },

    hydrateFromStorage: () => {
      set(buildInitialState());
    },

    resetForTests: () => {
      set({
        slots: [null, null, null],
        activeSlot: 0,
        showAllKinds: false,
        tolerance: "normal",
        norm: "band",
        tiltDbPerOct: DEFAULT_TARGET_TILT,
        visibility: { measured: true, target: true, expected: true, diff: false },
        showEqWithMeasurement: false,
        diffStyle: "line",
        smoothed: true,
        lastHeadphone: null,
        ownHeadphone: null,
        ownHpCurve: null,
        ownHpLoading: false,
        ownHpError: null,
        remoteCurves: {},
        remoteLoading: {},
        remoteErrors: {},
      });
    },
  };
});

/**
 * Fejhallgató-mérés van-e a grafikonon: van letöltött görbe, és az aktív cél nem szobai. Ilyenkor alapból a mért, a cél és
 * a várható görbe látszik, az EQ saját görbéje a kapcsolójával kérhető.
 */
export function headphoneMeasurementShown(
  s: Pick<TargetOverlayState, "ownHpCurve" | "slots" | "activeSlot">,
  libItems: readonly TargetCurveDoc[]
): boolean {
  if (!s.ownHpCurve) return false;
  const id = s.slots[s.activeSlot] ?? s.slots.find(Boolean) ?? null;
  return !id || targetKindOfId(id, libItems) !== "room";
}
