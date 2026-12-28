/**
 * A Rádió „Felfedezés” nézete: böngészés a közösségi állomáskatalógusban műfaj, ország, minőség és név szerint, laponként.
 * A keresést a motor végzi (`radio_search`), csak bekapcsolt katalógusnál. Az „Ajánlott” a programmal jön, ahhoz nem kell
 * katalógus. A válaszokat a `playerStore` adja át, a saját kéréseket az azonosító eleje (`RADIO_BROWSE_REQ`) jelöli.
 */
import { create } from "zustand";
import type { RadioSearchHit } from "@/store/playerStore";
import { homeCountry } from "@/utils/homeCountry";
import { sendEngineMessage } from "@/ws/session";

export const RADIO_BROWSE_REQ = "rb-";
export const RADIO_PAGE = 24;
export const RADIO_BROWSE_TIMEOUT_MS = 20000;

/** Műfajok a kínálat sorrendjében, és a katalógus hozzájuk tartozó címkéje. */
export const RADIO_GENRES = [
  { id: "jazz", tag: "jazz" },
  { id: "klasszikus", tag: "classical" },
  { id: "rock", tag: "rock" },
  { id: "pop", tag: "pop" },
  { id: "elektro", tag: "electronic" },
  { id: "chill", tag: "chillout" },
  { id: "blues", tag: "blues" },
  { id: "vilag", tag: "world music" },
  { id: "regi", tag: "oldies" },
  { id: "hirek", tag: "news" },
] as const;
export type RadioGenre = (typeof RADIO_GENRES)[number]["id"];

export interface RadioFilter {
  /** Műfaj, az ajánlottak, a saját ország adói („hazai”) vagy a veszteségmentes (FLAC) adók */
  genre: RadioGenre | "ajanlott" | "hazai" | "vesztesegmentes";
  text: string;
  /** Kétbetűs országkód; üres: mindegy */
  country: string;
  /** Legalább ennyi kbit/s; 0: mindegy */
  minRate: number;
}

interface RadioBrowseState extends RadioFilter {
  view: "own" | "discover" | null;
  page: number;
  items: RadioSearchHit[];
  more: boolean;
  loading: boolean;
  error: string | null;
  /** Az utoljára elküldött lekérdezés kulcsa: ugyanazt nem kérjük újra */
  key: string;
  req: string;
  setView: (view: "own" | "discover") => void;
  setFilter: (patch: Partial<RadioFilter>) => void;
  setPage: (page: number) => void;
  load: () => void;
  ingest: (m: { req?: string; state?: string; error?: string; more?: boolean; items?: RadioSearchHit[] }) => void;
}

/** A nézethez tartozó lekérdezés; `null`: nincs mit kérni (ajánlott, veszteségmentes, vagy túl rövid keresőszöveg). */
export function browseQuery(s: RadioFilter & { page: number }): Record<string, string | number> | null {
  // A közösségi katalógus kodekjelölése megbízhatatlan, ezért a „Veszteségmentes” lapon mindig az ellenőrzött lista látszik
  if (s.genre === "vesztesegmentes") return null;
  const text = s.text.trim();
  const tag = RADIO_GENRES.find((g) => g.id === s.genre)?.tag;
  const country = s.country || (s.genre === "hazai" ? homeCountry() : "");
  if (!tag && !country && text.length < 2) return null;
  return {
    ...(text.length >= 2 ? { q: text } : {}),
    ...(tag ? { tag } : {}),
    ...(country ? { country } : {}),
    ...(s.minRate > 0 ? { bitrateMin: s.minRate } : {}),
    offset: s.page * RADIO_PAGE,
    limit: RADIO_PAGE,
  };
}

let seq = 1;
let timer: ReturnType<typeof setTimeout> | null = null;
const clearTimer = () => {
  if (timer) clearTimeout(timer);
  timer = null;
};

export const useRadioBrowse = create<RadioBrowseState>((set, get) => ({
  view: null,
  genre: "ajanlott",
  text: "",
  country: "",
  minRate: 0,
  page: 0,
  items: [],
  more: false,
  loading: false,
  error: null,
  key: "",
  req: "",

  setView: (view) => set({ view }),
  setFilter: (patch) => set({ ...patch, page: 0 }),
  setPage: (page) => set({ page: Math.max(0, page) }),

  load: () => {
    const query = browseQuery(get());
    clearTimer();
    if (!query) {
      set({ key: "", req: "", items: [], more: false, loading: false, error: null });
      return;
    }
    const req = `${RADIO_BROWSE_REQ}${seq++}`;
    set({ key: JSON.stringify(query), req, loading: true, error: null });
    if (!sendEngineMessage({ type: "radio_search", ...query, req })) {
      set({ loading: false, error: "connect", items: [], more: false });
      return;
    }
    // A motor egy megszakított keresésre nem felel (például közben a telefon is keresett)
    timer = setTimeout(() => {
      timer = null;
      if (get().req === req && get().loading) set({ req: "", loading: false, error: "timeout", items: [], more: false });
    }, RADIO_BROWSE_TIMEOUT_MS);
  },

  ingest: (m) => {
    if (!m.req || m.req !== get().req || m.state === "searching") return;
    clearTimer();
    set({ loading: false, error: m.error || null, items: Array.isArray(m.items) ? m.items : [], more: Boolean(m.more) && !m.error });
  },
}));
