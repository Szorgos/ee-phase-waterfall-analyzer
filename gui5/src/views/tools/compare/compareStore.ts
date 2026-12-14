/**
 * Eszközök › Összevetés oldal állapota (J5, zustand + `localStorage` `aqulify_hpc_v1`).
 *
 * Szabályok (terv 2.5 + alterv 3b-2):
 * - Legfeljebb 3 fejhallgató (`MAX_COMPARE_HEADPHONES = 3`).
 * - A helyi tárban csak a választott elemek metaadata és a kapcsolók vannak; a görbék a `hpCurveCache`-ben élnek.
 * - Hálózati letöltés (`fetch`) kizárólag felhasználói kattintásra történik, oldalnyitásra soha.
 * - WS-üzenetet soha nem küld.
 * - A „hiba” görbe alapból KI, a sávcímke-csík alapból BE (`showBandLabels: true`).
 */
import { create } from "zustand";
import {
  FrParseError,
  parseFrequencyResponse,
  type FrCurve,
} from "@/dsp/headphoneTarget";
import {
  classifyLoadError,
  loadAutoEqMeasurement,
  loadAutoEqTarget,
  measurementCacheKey,
  readCachedCurve,
  targetCacheKey,
} from "@/dsp/hpCurveCache";
import { getHpFitRunner } from "@/dsp/hpFitRunner";
import {
  AUTOEQ_TARGET_NAMES,
  classifyIndexItem,
  type AutoEqTargetName,
  type FormFactor,
  type IndexItemLike,
} from "@/dsp/rigMap";
import type { TolerancePreset } from "@/dsp/targetBand";
import { targetGrid, type TargetCurveDoc } from "@/dsp/targetLibrary";
import type { HpCompareSeriesKind } from "@/theme/chartSeries";
import type { EqBandPayload } from "@/ws/protocol";
import {
  resolveHeadphoneTargetRaw,
  type CompareNormMode,
} from "./compareMath";

export const COMPARE_STORAGE_KEY = "aqulify_hpc_v1";
export const MAX_COMPARE_HEADPHONES = 3;

export type SeriesVisibility = Record<HpCompareSeriesKind, boolean>;

export function defaultSeriesVisibility(): SeriesVisibility {
  return {
    "hp-raw": true,
    "hp-target": true,
    "hp-eq": false,
    "hp-equalized": false,
    "hp-error": false,
  };
}

export interface CompareHeadphoneItem {
  id: string;
  name: string;
  /** AutoEq-nál a mérő neve (`item.source`), saját fájlnál üres. */
  source: string;
  originKind: "autoeq" | "file";
  indexItem?: IndexItemLike;
  form: FormFactor;
  /** Állandó színsorszám a `--series-1..3`-ból (0, 1 vagy 2). */
  colorIndex: number;
  /** Választott fejhallgató/IEM célgörbe azonosítója (`builtin:...`, `autoeq:...`, `lib:...`) vagy null. */
  targetId: string | null;
  visible: SeriesVisibility;
  /** Igaz, ha a saját fejhallgatóhoz az aktív EQ görbéjét jelenítjük meg (WS nélkül). */
  useActiveEq: boolean;
  /** Memóriában tartott nyers mérés (AutoEq-nál a `hpCurveCache`-ből töltve). */
  rawCurve: FrCurve | null;
  loading: boolean;
  error: string | null;
  /** A `getHpFitRunner`-rel helyben kiszámolt javítás sávjai. */
  fittedBands: EqBandPayload[] | null;
  fitting: boolean;
  fitError: string | null;
}

interface PersistedItem {
  id: string;
  name: string;
  source: string;
  originKind: "autoeq" | "file";
  indexItem?: IndexItemLike;
  form: FormFactor;
  colorIndex: number;
  targetId: string | null;
  visible: SeriesVisibility;
  useActiveEq: boolean;
}

interface PersistedCompareState {
  v: 1;
  items: PersistedItem[];
  norm: CompareNormMode;
  smoothing: boolean;
  showBandLabels: boolean;
  tolerance: TolerancePreset;
}

const VALID_NORMS: readonly CompareNormMode[] = ["band_200_4k", "1k", "500"];
const VALID_TOLS: readonly TolerancePreset[] = ["tight", "normal", "wide"];
const VALID_FORMS: readonly FormFactor[] = ["over-ear", "in-ear", "earbud", "unknown"];

function getStorage(): Storage | null {
  try {
    return typeof localStorage !== "undefined" ? localStorage : null;
  } catch {
    return null;
  }
}

function defaultTargetForForm(form: FormFactor): string {
  return form === "in-ear" || form === "earbud" ? "builtin:iem_neutral" : "builtin:hp_neutral";
}

function sanitizeVisibility(v: unknown): SeriesVisibility {
  const def = defaultSeriesVisibility();
  if (!v || typeof v !== "object") return def;
  const o = v as Record<string, unknown>;
  return {
    "hp-raw": typeof o["hp-raw"] === "boolean" ? o["hp-raw"] : def["hp-raw"],
    "hp-target": typeof o["hp-target"] === "boolean" ? o["hp-target"] : def["hp-target"],
    "hp-eq": typeof o["hp-eq"] === "boolean" ? o["hp-eq"] : def["hp-eq"],
    "hp-equalized": typeof o["hp-equalized"] === "boolean" ? o["hp-equalized"] : def["hp-equalized"],
    "hp-error": typeof o["hp-error"] === "boolean" ? o["hp-error"] : def["hp-error"],
  };
}

function readPersistedCompare(): {
  items: CompareHeadphoneItem[];
  norm: CompareNormMode;
  smoothing: boolean;
  showBandLabels: boolean;
  tolerance: TolerancePreset;
  remoteTargetCurves: Record<string, FrCurve>;
} {
  const defaults = {
    items: [] as CompareHeadphoneItem[],
    norm: "band_200_4k" as CompareNormMode,
    smoothing: true,
    showBandLabels: true,
    tolerance: "normal" as TolerancePreset,
    remoteTargetCurves: {} as Record<string, FrCurve>,
  };
  const st = getStorage();
  if (!st) return defaults;
  try {
    const raw = st.getItem(COMPARE_STORAGE_KEY);
    if (!raw) return defaults;
    const obj = JSON.parse(raw) as Partial<PersistedCompareState> | null;
    if (!obj || typeof obj !== "object") return defaults;

    const norm = VALID_NORMS.includes(obj.norm as CompareNormMode)
      ? (obj.norm as CompareNormMode)
      : defaults.norm;
    const smoothing = typeof obj.smoothing === "boolean" ? obj.smoothing : defaults.smoothing;
    const showBandLabels =
      typeof obj.showBandLabels === "boolean" ? obj.showBandLabels : defaults.showBandLabels;
    const tolerance = VALID_TOLS.includes(obj.tolerance as TolerancePreset)
      ? (obj.tolerance as TolerancePreset)
      : defaults.tolerance;

    const items: CompareHeadphoneItem[] = [];
    const remoteTargetCurves: Record<string, FrCurve> = {};
    const seenIds = new Set<string>();
    const rawItems = Array.isArray(obj.items) ? obj.items : [];

    for (const rawIt of rawItems) {
      if (items.length >= MAX_COMPARE_HEADPHONES) break;
      if (!rawIt || typeof rawIt !== "object") continue;
      const it = rawIt as Partial<PersistedItem>;
      if (typeof it.id !== "string" || !it.id || seenIds.has(it.id)) continue;
      if (typeof it.name !== "string" || !it.name) continue;
      // Saját fájlból betöltött görbe nem él a gyorsítótárban, újratöltéskor kihagyjuk
      if (it.originKind !== "autoeq" || !it.indexItem) continue;
      seenIds.add(it.id);

      const form = VALID_FORMS.includes(it.form as FormFactor) ? (it.form as FormFactor) : "unknown";
      const cached = readCachedCurve(measurementCacheKey(it.indexItem));
      const targetId = typeof it.targetId === "string" && it.targetId ? it.targetId : null;
      if (targetId && targetId.startsWith("autoeq:")) {
        const tName = targetId.slice("autoeq:".length) as AutoEqTargetName;
        if (AUTOEQ_TARGET_NAMES.includes(tName)) {
          const tc = readCachedCurve(targetCacheKey(tName));
          if (tc) remoteTargetCurves[tName] = tc.curve;
        }
      }

      items.push({
        id: it.id,
        name: it.name,
        source: typeof it.source === "string" ? it.source : "",
        originKind: "autoeq",
        indexItem: it.indexItem,
        form,
        colorIndex:
          typeof it.colorIndex === "number" && it.colorIndex >= 0 && it.colorIndex < MAX_COMPARE_HEADPHONES
            ? it.colorIndex
            : items.length,
        targetId,
        visible: sanitizeVisibility(it.visible),
        useActiveEq: Boolean(it.useActiveEq),
        rawCurve: cached ? cached.curve : null,
        loading: false,
        error: null,
        fittedBands: null,
        fitting: false,
        fitError: null,
      });
    }

    return { items, norm, smoothing, showBandLabels, tolerance, remoteTargetCurves };
  } catch {
    return defaults;
  }
}

function persistCompare(state: {
  items: CompareHeadphoneItem[];
  norm: CompareNormMode;
  smoothing: boolean;
  showBandLabels: boolean;
  tolerance: TolerancePreset;
}): void {
  const st = getStorage();
  if (!st) return;
  try {
    const payload: PersistedCompareState = {
      v: 1,
      items: state.items
        .filter((it) => it.originKind === "autoeq" && Boolean(it.indexItem))
        .slice(0, MAX_COMPARE_HEADPHONES)
        .map((it) => ({
          id: it.id,
          name: it.name,
          source: it.source,
          originKind: it.originKind,
          indexItem: it.indexItem,
          form: it.form,
          colorIndex: it.colorIndex,
          targetId: it.targetId,
          visible: it.visible,
          useActiveEq: it.useActiveEq,
        })),
      norm: state.norm,
      smoothing: state.smoothing,
      showBandLabels: state.showBandLabels,
      tolerance: state.tolerance,
    };
    st.setItem(COMPARE_STORAGE_KEY, JSON.stringify(payload));
  } catch {
    // Ha a tár megtelt, a memóriabeli állapot ettől még működik
  }
}

function nextFreeColorIndex(items: readonly CompareHeadphoneItem[]): number {
  const used = new Set(items.map((it) => it.colorIndex));
  for (let i = 0; i < MAX_COMPARE_HEADPHONES; i++) {
    if (!used.has(i)) return i;
  }
  return items.length % MAX_COMPARE_HEADPHONES;
}

export interface CompareState {
  items: CompareHeadphoneItem[];
  norm: CompareNormMode;
  smoothing: boolean;
  showBandLabels: boolean;
  tolerance: TolerancePreset;
  remoteTargetCurves: Record<string, FrCurve>;
  remoteTargetLoading: Record<string, boolean>;
  remoteTargetErrors: Record<string, string | null>;

  /** AutoEq fejhallgató felvétele és mérésének betöltése (kizárólag kattintásra hívandó). */
  addAutoEqHeadphone: (item: IndexItemLike, isOwnHeadphone?: boolean) => Promise<boolean>;
  /** Gyorsítótárból hiányzó, korábban elmentett AutoEq fejhallgató mérésének letöltése kattintásra. */
  retryLoadHeadphone: (id: string) => Promise<boolean>;
  /** Helyi mérésfájl felvétele (`parseFrequencyResponse`). */
  addOwnFileHeadphone: (fileName: string, text: string) => { ok: true; id: string } | { ok: false; error: string };
  removeHeadphone: (id: string) => void;
  setHeadphoneTarget: (id: string, targetId: string | null) => void;
  toggleSeriesVisible: (id: string, kind: HpCompareSeriesKind) => void;
  setUseActiveEq: (id: string, on: boolean) => void;
  /** Javítás számolása a meglévő `getHpFitRunner` futtatóval (helyben, WS nélkül). */
  computeCorrectionFor: (
    id: string,
    sampleRate: number,
    libraryItems: readonly TargetCurveDoc[]
  ) => Promise<boolean>;
  loadResearchTarget: (name: AutoEqTargetName) => Promise<boolean>;
  setNorm: (norm: CompareNormMode) => void;
  setSmoothing: (on: boolean) => void;
  setShowBandLabels: (on: boolean) => void;
  setTolerance: (tol: TolerancePreset) => void;
  hydrateFromStorage: () => void;
  resetForTests: () => void;
}

function makeInitial() {
  const p = readPersistedCompare();
  return {
    ...p,
    remoteTargetLoading: {} as Record<string, boolean>,
    remoteTargetErrors: {} as Record<string, string | null>,
  };
}

export const useCompareStore = create<CompareState>((set, get) => {
  const save = () => {
    const s = get();
    persistCompare({
      items: s.items,
      norm: s.norm,
      smoothing: s.smoothing,
      showBandLabels: s.showBandLabels,
      tolerance: s.tolerance,
    });
  };

  return {
    ...makeInitial(),

    addAutoEqHeadphone: async (item, isOwnHeadphone = false) => {
      const id = `autoeq:${item.path}`;
      const cur = get();
      if (cur.items.some((x) => x.id === id)) return false;
      if (cur.items.length >= MAX_COMPARE_HEADPHONES) return false;

      const { form } = classifyIndexItem(item);
      const cached = readCachedCurve(measurementCacheKey(item));
      const newEntry: CompareHeadphoneItem = {
        id,
        name: item.name,
        source: item.source,
        originKind: "autoeq",
        indexItem: item,
        form,
        colorIndex: nextFreeColorIndex(cur.items),
        targetId: defaultTargetForForm(form),
        visible: defaultSeriesVisibility(),
        useActiveEq: isOwnHeadphone,
        rawCurve: cached ? cached.curve : null,
        loading: !cached,
        error: null,
        fittedBands: null,
        fitting: false,
        fitError: null,
      };

      set((prev) => ({ items: [...prev.items, newEntry] }));
      save();

      if (cached) return true;

      try {
        const res = await loadAutoEqMeasurement(item);
        set((prev) => ({
          items: prev.items.map((x) =>
            x.id === id ? { ...x, rawCurve: res.curve, loading: false, error: null } : x
          ),
        }));
        return true;
      } catch (e: unknown) {
        const info = classifyLoadError(e);
        set((prev) => ({
          items: prev.items.map((x) =>
            x.id === id ? { ...x, loading: false, error: info.kind } : x
          ),
        }));
        return false;
      }
    },

    retryLoadHeadphone: async (id) => {
      const entry = get().items.find((x) => x.id === id);
      if (!entry || entry.originKind !== "autoeq" || !entry.indexItem) return false;
      set((prev) => ({
        items: prev.items.map((x) => (x.id === id ? { ...x, loading: true, error: null } : x)),
      }));
      try {
        const res = await loadAutoEqMeasurement(entry.indexItem);
        set((prev) => ({
          items: prev.items.map((x) =>
            x.id === id ? { ...x, rawCurve: res.curve, loading: false, error: null } : x
          ),
        }));
        return true;
      } catch (e: unknown) {
        const info = classifyLoadError(e);
        set((prev) => ({
          items: prev.items.map((x) =>
            x.id === id ? { ...x, loading: false, error: info.kind } : x
          ),
        }));
        return false;
      }
    },

    addOwnFileHeadphone: (fileName, text) => {
      const cur = get();
      if (cur.items.length >= MAX_COMPARE_HEADPHONES) {
        return { ok: false, error: "limit" };
      }
      let curve: FrCurve;
      try {
        curve = parseFrequencyResponse(text);
      } catch (e: unknown) {
        const code = e instanceof FrParseError ? e.code : "parse";
        return { ok: false, error: code };
      }
      const cleanName = fileName.replace(/\.[^.]*$/, "").trim() || fileName;
      const id = `file:${Date.now().toString(36)}:${Math.random().toString(36).slice(2, 6)}`;
      const entry: CompareHeadphoneItem = {
        id,
        name: cleanName,
        source: fileName,
        originKind: "file",
        form: "unknown",
        colorIndex: nextFreeColorIndex(cur.items),
        targetId: "builtin:hp_neutral",
        visible: defaultSeriesVisibility(),
        useActiveEq: false,
        rawCurve: curve,
        loading: false,
        error: null,
        fittedBands: null,
        fitting: false,
        fitError: null,
      };
      set((prev) => ({ items: [...prev.items, entry] }));
      return { ok: true, id };
    },

    removeHeadphone: (id) => {
      set((prev) => ({ items: prev.items.filter((x) => x.id !== id) }));
      save();
    },

    setHeadphoneTarget: (id, targetId) => {
      const clean = targetId && targetId.trim().length > 0 ? targetId.trim() : null;
      set((prev) => ({
        items: prev.items.map((x) =>
          x.id === id
            ? {
                ...x,
                targetId: clean,
                // Ha a célt megváltoztatták, az előző célra számolt javítás elévül
                fittedBands: null,
                fitError: null,
              }
            : x
        ),
      }));
      save();
      if (clean && clean.startsWith("autoeq:")) {
        const name = clean.slice("autoeq:".length) as AutoEqTargetName;
        if (AUTOEQ_TARGET_NAMES.includes(name) && !get().remoteTargetCurves[name]) {
          void get().loadResearchTarget(name);
        }
      }
    },

    toggleSeriesVisible: (id, kind) => {
      set((prev) => ({
        items: prev.items.map((x) =>
          x.id === id
            ? { ...x, visible: { ...x.visible, [kind]: !x.visible[kind] } }
            : x
        ),
      }));
      save();
    },

    setUseActiveEq: (id, on) => {
      set((prev) => ({
        items: prev.items.map((x) =>
          x.id === id
            ? {
                ...x,
                useActiveEq: on,
                visible: on ? { ...x.visible, "hp-eq": true, "hp-equalized": true } : x.visible,
              }
            : x
        ),
      }));
      save();
    },

    computeCorrectionFor: async (id, sampleRate, libraryItems) => {
      const st = get();
      const entry = st.items.find((x) => x.id === id);
      if (!entry || !entry.rawCurve || !entry.targetId) return false;
      const grid = targetGrid();
      const resolvedTgt = resolveHeadphoneTargetRaw(
        entry.targetId,
        grid,
        libraryItems,
        st.remoteTargetCurves
      );
      if (!resolvedTgt) return false;

      set((prev) => ({
        items: prev.items.map((x) =>
          x.id === id ? { ...x, fitting: true, fitError: null } : x
        ),
      }));

      const outcome = await getHpFitRunner().run({
        measurement: { L: entry.rawCurve },
        baseTarget: { freq: grid, db: resolvedTgt.rawDb },
        form: entry.form,
        sampleRate,
      });

      if (!outcome.ok) {
        set((prev) => ({
          items: prev.items.map((x) =>
            x.id === id ? { ...x, fitting: false, fitError: outcome.error } : x
          ),
        }));
        return false;
      }

      set((prev) => ({
        items: prev.items.map((x) =>
          x.id === id
            ? {
                ...x,
                fitting: false,
                fitError: null,
                useActiveEq: false,
                fittedBands: outcome.result.bands,
                visible: { ...x.visible, "hp-eq": true, "hp-equalized": true },
              }
            : x
        ),
      }));
      save();
      return true;
    },

    loadResearchTarget: async (name) => {
      const cached = readCachedCurve(targetCacheKey(name));
      if (cached) {
        set((prev) => ({
          remoteTargetCurves: { ...prev.remoteTargetCurves, [name]: cached.curve },
          remoteTargetLoading: { ...prev.remoteTargetLoading, [name]: false },
          remoteTargetErrors: { ...prev.remoteTargetErrors, [name]: null },
        }));
        return true;
      }
      set((prev) => ({
        remoteTargetLoading: { ...prev.remoteTargetLoading, [name]: true },
        remoteTargetErrors: { ...prev.remoteTargetErrors, [name]: null },
      }));
      try {
        const res = await loadAutoEqTarget(name);
        set((prev) => ({
          remoteTargetCurves: { ...prev.remoteTargetCurves, [name]: res.curve },
          remoteTargetLoading: { ...prev.remoteTargetLoading, [name]: false },
          remoteTargetErrors: { ...prev.remoteTargetErrors, [name]: null },
        }));
        return true;
      } catch (e: unknown) {
        const info = classifyLoadError(e);
        set((prev) => ({
          remoteTargetLoading: { ...prev.remoteTargetLoading, [name]: false },
          remoteTargetErrors: { ...prev.remoteTargetErrors, [name]: info.kind },
        }));
        return false;
      }
    },

    setNorm: (norm) => {
      if (!VALID_NORMS.includes(norm)) return;
      set({ norm });
      save();
    },

    setSmoothing: (smoothing) => {
      set({ smoothing: Boolean(smoothing) });
      save();
    },

    setShowBandLabels: (showBandLabels) => {
      set({ showBandLabels: Boolean(showBandLabels) });
      save();
    },

    setTolerance: (tolerance) => {
      if (!VALID_TOLS.includes(tolerance)) return;
      set({ tolerance });
      save();
    },

    hydrateFromStorage: () => {
      set(makeInitial());
    },

    resetForTests: () => {
      set({
        items: [],
        norm: "band_200_4k",
        smoothing: true,
        showBandLabels: true,
        tolerance: "normal",
        remoteTargetCurves: {},
        remoteTargetLoading: {},
        remoteTargetErrors: {},
      });
    },
  };
});
