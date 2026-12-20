import { create } from "zustand";
import type { ChartZoomState } from "@/components/chart/chartZoom";
import { TUNING_DEFAULT_HZ, TUNING_MAX_HZ, TUNING_MIN_HZ, type NoteNotation } from "@/dsp/musicNote";

const STORAGE_KEY = "aqulify_chart_cursor";

/** A kurzor és a sávcsík beállításai: minden grafikonra közösek, a böngésző tárában megmaradnak. */
export interface CursorPrefs {
  noteOn: boolean;
  /** `null` = a felület nyelve szerint (magyarul `h`, egyébként `b`). */
  notation: NoteNotation | null;
  tuningHz: number;
  /** `null` = automatikus (telefonon ki, különben be). */
  bandsOn: boolean | null;
}

export const resolveNotation = (notation: NoteNotation | null, lang: string): NoteNotation =>
  notation ?? (lang === "hu" ? "h" : "b");

/** A tárolt beállítások beolvasása; minden mező ellenőrizve, ismeretlen érték helyett az alapérték. */
export function readCursorPrefs(): CursorPrefs {
  const def: CursorPrefs = { noteOn: true, notation: null, tuningHz: TUNING_DEFAULT_HZ, bandsOn: null };
  try {
    const o = JSON.parse(localStorage.getItem(STORAGE_KEY) ?? "{}") as Partial<Record<keyof CursorPrefs, unknown>>;
    const hz = o.tuningHz;
    return {
      noteOn: typeof o.noteOn === "boolean" ? o.noteOn : def.noteOn,
      notation: o.notation === "h" || o.notation === "b" ? o.notation : null,
      tuningHz: typeof hz === "number" && hz >= TUNING_MIN_HZ && hz <= TUNING_MAX_HZ ? hz : def.tuningHz,
      bandsOn: typeof o.bandsOn === "boolean" ? o.bandsOn : null,
    };
  } catch {
    return def;
  }
}

/**
 * A grafikonok megjelenítési beállításai. A rejtett görbék, a táblázatos nézet és a nagyítás grafikononként (`chartId`),
 * csak a munkamenet idejére; a kurzor beállításai (`cursor`) a böngésző tárában is megmaradnak. A motorhoz nem kerül semmi.
 */
interface ChartPrefsState {
  /**
   * A felhasználó kapcsolása görbénként: `true` = rejtett, `false` = látható. Ha nincs bejegyzés, a görbe
   * `defaultHidden` mezője dönt (U3c: a „Korrigált (számolt)” ellenőrző mérés mellett alapból rejtett).
   */
  hidden: Record<string, boolean>;
  table: Record<string, boolean>;
  /** J3: grafikononként megőrzött X/Y nagyítás a munkamenet idejére. */
  zoom: Record<string, ChartZoomState>;
  cursor: CursorPrefs;
  /** `defaultHidden`: a görbe alapállapota (a bejegyzés nélküli állapot ebből jön, a kapcsolás ezt fordítja meg). */
  toggleHidden: (chartId: string, seriesId: string, defaultHidden?: boolean) => void;
  setTable: (chartId: string, on: boolean) => void;
  setZoom: (chartId: string, next: ChartZoomState | null) => void;
  setCursorPref: <K extends keyof CursorPrefs>(key: K, value: CursorPrefs[K]) => void;
}

export const hiddenKey = (chartId: string, seriesId: string) => `${chartId}:${seriesId}`;

/** A görbe rejtett-e: a felhasználó kapcsolása, ennek hiányában az alapállapot. */
export function isSeriesHidden(
  hidden: Readonly<Record<string, boolean>>,
  chartId: string,
  seriesId: string,
  defaultHidden = false
): boolean {
  const v = hidden[hiddenKey(chartId, seriesId)];
  return typeof v === "boolean" ? v : defaultHidden;
}

export const useChartPrefs = create<ChartPrefsState>((set, get) => ({
  hidden: {},
  table: {},
  zoom: {},
  cursor: readCursorPrefs(),
  toggleHidden: (chartId, seriesId, defaultHidden = false) =>
    set((prev) => {
      const k = hiddenKey(chartId, seriesId);
      const now = isSeriesHidden(prev.hidden, chartId, seriesId, defaultHidden);
      return { hidden: { ...prev.hidden, [k]: !now } };
    }),
  setTable: (chartId, on) => set((prev) => ({ table: { ...prev.table, [chartId]: on } })),
  setZoom: (chartId, next) =>
    set((prev) => {
      const empty = !next || (next.x === null && next.y === null);
      if (empty) {
        if (!(chartId in prev.zoom)) return prev;
        const copy = { ...prev.zoom };
        delete copy[chartId];
        return { zoom: copy };
      }
      return { zoom: { ...prev.zoom, [chartId]: next } };
    }),
  setCursorPref: (key, value) => {
    set((prev) => ({ cursor: { ...prev.cursor, [key]: value } }));
    try {
      localStorage.setItem(STORAGE_KEY, JSON.stringify(get().cursor));
    } catch {
      // Figyelmen kívül hagyható (privát ablak, tiltott tár)
    }
  },
}));
