import { create } from "zustand";
import type { LibraryTarget } from "@/store/libraryTargets";
import { sendEngineMessage } from "@/ws/session";

/**
 * A Zenetár Filmek füle (caps „films”): az összes film egy listában, a motor által felismert sorozatokkal
 * (`library_films`). A lapokat egyszerre cseréli le, így frissítéskor nincs villanás és félkész lista.
 */
export const FILMS_CAP = "films";
const PAGE = 2000;
/** Ennyiszer kezdi elölről, ha lapozás közben változik a tár; utána a legutóbbi egyben lévő lista marad. */
const MAX_RESTART = 5;
/** Ennyi ideig várunk egy lapra; a régi lista addig és utána is látszik. */
export const FILMS_TIMEOUT_MS = 10_000;

export interface LibraryFilm {
  id: string;
  title: string;
  folder: string;
  added: number;
  /** 0: nem ismert */
  duration: number;
  position: number;
  watched: boolean;
  /** 1 = legutóbb megnyitott, 2 = az előtti… */
  recent?: number;
  series?: string;
  season?: number;
  episode?: number;
}

export interface LibraryFilmFolder {
  id: string;
  name: string;
  parent?: string;
}

export interface LibrarySeries {
  id: string;
  name: string;
  folder: string;
  count: number;
  watched: number;
  /** A soron következő rész; hiányzik, ha mindet megnézték */
  next?: string;
  seasons: Array<{ season: number; count: number }>;
}

interface FilmsMessage {
  rev?: number;
  offset?: number;
  total?: number;
  items?: LibraryFilm[];
  folders?: LibraryFilmFolder[];
  series?: LibrarySeries[];
}

export type FilmsMode = "shelves" | "list" | "folders";
export type FilmSort = "name" | "added";
const MODE_KEY = "aqulify_lib_films_view", SORT_KEY = "aqulify_lib_films_sort";

function stored<T extends string>(key: string, allowed: readonly T[]): T {
  try {
    const v = localStorage.getItem(key) as T | null;
    return v && allowed.includes(v) ? v : allowed[0]!;
  } catch {
    return allowed[0]!;
  }
}
function keep(key: string, value: string): void {
  try {
    localStorage.setItem(key, value);
  } catch {
    // a választás e nélkül is érvényes erre az alkalomra
  }
}

interface FilmState {
  /** Megjött-e már a lista (az üres tár és a betöltés más szöveget kap) */
  loaded: boolean;
  /** Az utolsó kérés hibája: a motor kódja, vagy "timeout"; "" = nincs. Csak lista nélkül kell kiírni. */
  error: string;
  films: LibraryFilm[];
  folders: LibraryFilmFolder[];
  series: LibrarySeries[];
  mode: FilmsMode;
  sort: FilmSort;
  query: string;
  load: () => void;
  ingest: (msg: FilmsMessage) => void;
  /** A motor hibát adott: igaz, ha a filmlista kérésére jött */
  fail: (code: string) => boolean;
  forget: () => void;
  setMode: (mode: FilmsMode) => void;
  setSort: (sort: FilmSort) => void;
  setQuery: (query: string) => void;
}

/** Az úton lévő lapozás; amíg tart, az újabb kérés csak megjegyzi, hogy a végén még egyszer kell */
let paging: { rev?: number; items: LibraryFilm[]; folders: LibraryFilmFolder[]; series: LibrarySeries[]; restarts: number; again: boolean } | null = null;
let timer: ReturnType<typeof setTimeout> | undefined;
function ask(offset: number): void {
  clearTimeout(timer);
  timer = setTimeout(() => useFilmStore.getState().fail("timeout"), FILMS_TIMEOUT_MS);
  sendEngineMessage({ type: "library_films", offset, limit: PAGE });
}
function stopPaging(): void {
  paging = null;
  clearTimeout(timer);
}

export const useFilmStore = create<FilmState>((set, get) => ({
  loaded: false,
  error: "",
  films: [],
  folders: [],
  series: [],
  mode: stored(MODE_KEY, ["shelves", "list", "folders"]),
  sort: stored(SORT_KEY, ["name", "added"]),
  query: "",

  load: () => {
    if (paging) { paging.again = true; return; }
    paging = { items: [], folders: [], series: [], restarts: 0, again: false };
    if (get().error) set({ error: "" });
    ask(0);
  },

  fail: (code) => {
    if (!paging) return false;
    stopPaging();
    set({ error: code });
    return true;
  },

  ingest: (m) => {
    if (!paging) return;
    const offset = m.offset ?? 0;
    if (offset > 0 && (m.rev !== paging.rev || offset !== paging.items.length)) {
      if (++paging.restarts > MAX_RESTART) { get().fail("changing"); return; }
      paging.items = [];
      ask(0);
      return;
    }
    if (offset === 0) Object.assign(paging, { rev: m.rev, items: [], folders: m.folders ?? [], series: m.series ?? [] });
    const got = m.items ?? [];
    paging.items = paging.items.concat(got);
    if (got.length > 0 && paging.items.length < (m.total ?? 0)) { ask(paging.items.length); return; }
    const { items, folders, series, again } = paging;
    stopPaging();
    set({ loaded: true, error: "", films: items, folders, series });
    if (again) get().load();
  },

  // Másik gép: az előző gép filmjei nem maradhatnak kint
  forget: () => { stopPaging(); set({ loaded: false, error: "", films: [], folders: [], series: [] }); },

  setMode: (mode) => { set({ mode }); keep(MODE_KEY, mode); },
  setSort: (sort) => { set({ sort }); keep(SORT_KEY, sort); },
  setQuery: (query) => set({ query }),
}));

/** Megszakadt kapcsolat: csak a félbeszakadt lapozás eldobása; a már látszó lista marad. */
export const dropFilmPaging = (): void => stopPaging();

/** Megnézett / még nem látott; az új lista a motor számlálójára jön meg. */
export function markWatched(ids: readonly string[], on: boolean): void {
  if (ids.length > 0) sendEngineMessage({ type: "library_films_watched", ids: [...ids], on });
}

/** Egy sorozat részei évad, azon belül rész szerint; a sorszám nélküliek a végén, a motor sorrendjében. */
export function episodesOf(films: readonly LibraryFilm[], seriesId: string): LibraryFilm[] {
  const n = (x: number | undefined) => x ?? Number.MAX_SAFE_INTEGER;
  return films.filter((f) => f.series === seriesId).sort((a, b) => n(a.season) - n(b.season) || n(a.episode) - n(b.episode));
}

export const filmTarget = (f: LibraryFilm): LibraryTarget => ({ kind: "video", id: f.id, title: f.title });
export const seriesTarget = (s: LibrarySeries, episodes: readonly LibraryFilm[]): LibraryTarget =>
  ({ kind: "video", id: s.id, key: `series:${s.id}`, title: s.name, ids: episodes.map((e) => e.id) });

/** A sorozat részei a megadott résztől, sorban. */
export function playEpisodes(episodes: readonly LibraryFilm[], start: string | undefined, fromStart = false): void {
  if (episodes.length === 0) return;
  sendEngineMessage({ type: "queue_shuffle", on: false });
  sendEngineMessage({
    type: "queue_play",
    sources: [{ source: "videos", ids: episodes.map((e) => e.id) }],
    ...(start ? { start } : {}),
    ...(fromStart ? { fromStart: true } : {}),
  });
}

/**
 * A rész saját címe a fájlnévből: a sorozat neve és a sorszám nélkül („Kőhegyi rév S01E05 – A fagyott kötél” → „A fagyott
 * kötél”). Üres, ha nem marad semmi; ha a név nem a sorozatéval kezdődik, a teljes cím marad.
 */
export function episodeName(title: string, series: string): string {
  const plain = (s: string) => s.replace(/[._]+/g, " ").replace(/\s+/g, " ").trim();
  const full = plain(title), name = plain(series);
  if (!name || !full.toLocaleLowerCase().startsWith(name.toLocaleLowerCase())) return full;
  const rest = full.slice(name.length);
  if (rest && /^[\p{L}\p{N}]/u.test(rest)) return full;   // „Rév” sorozat, „Révkalauz” című film: nem ugyanaz a szó
  return rest
    .replace(/^[\s\-–—:,()[\]]*(?:s\d{1,3}\s*e\d{1,4}|\d{1,2}x\d{1,3}|e(?:p)?\s?\d{1,4}|\d{1,4})(?![\p{L}\p{N}])/iu, "")
    .replace(/^[\s\-–—:,.()[\]]+/, "")
    .trim();
}
