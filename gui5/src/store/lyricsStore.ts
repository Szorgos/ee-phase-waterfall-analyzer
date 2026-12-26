import { useSyncExternalStore } from "react";
import { create } from "zustand";
import type { ServerMessage } from "@/ws/protocol";
import { sendEngineMessage } from "@/ws/session";

export interface LyricLine {
  /** Másodperc; csak időzített szövegnél van */
  t?: number;
  /** Üres: hangszeres rész. A „\n” egy egységbe tartozó sorokat választ el (pl. fordítás). */
  text: string;
}

export interface LyricsDoc {
  id: string;
  source: "lrc" | "tag" | "txt" | "";
  synced: boolean;
  lines: LyricLine[];
}

/** Ennyi idő után kérjük újra a szöveget, ha a válasz elveszett (pl. közben megszakadt a kapcsolat). */
export const LYRICS_RETRY_MS = 5000;

interface LyricsState {
  /** A szóló szám szövegének azonosítója (status.media.lyrics); üres: nincs szöveg */
  id: string;
  /** Csak az `id`-hez tartozó szöveg; a válaszig null */
  doc: LyricsDoc | null;
  requestedAt: number;
  /** Minden állapotüzenetnél: új azonosítónál (vagy elveszett válasznál) lekéri a szöveget. */
  follow: (id: string, now: number) => void;
  ingest: (msg: ServerMessage) => void;
}

function readLines(raw: unknown, synced: boolean): LyricLine[] {
  if (!Array.isArray(raw)) return [];
  const out: LyricLine[] = [];
  for (const x of raw as Array<{ t?: unknown; text?: unknown }>) {
    if (typeof x?.text !== "string") continue;
    if (!synced) out.push({ text: x.text });
    else if (typeof x.t === "number" && Number.isFinite(x.t)) out.push({ t: x.t, text: x.text });
  }
  return out;
}

export const useLyricsStore = create<LyricsState>((set, get) => ({
  id: "",
  doc: null,
  requestedAt: 0,

  follow: (id, now) => {
    const s = get();
    if (id !== s.id) set({ id, doc: null, requestedAt: 0 });
    else if (!id || s.doc || now - s.requestedAt < LYRICS_RETRY_MS) return;
    if (!id) return;
    set({ requestedAt: now });
    sendEngineMessage({ type: "get_media_lyrics", id });
  },

  ingest: (msg) => {
    if (msg.type !== "media_lyrics") return;
    const m = msg as { id?: unknown; source?: unknown; synced?: unknown; lines?: unknown };
    // Egy előző szám későn érkező válasza nem kerülhet a mostani mellé
    if (typeof m.id !== "string" || !m.id || m.id !== get().id) return;
    const synced = m.synced === true;
    const source = m.source === "lrc" || m.source === "tag" || m.source === "txt" ? m.source : "";
    set({ doc: { id: m.id, source, synced, lines: readLines(m.lines, synced) } });
  },
}));

/**
 * Melyik sor szól a `pos` helyen (-1: még egyik sem). `prev`: az eddigi sor; az állapotüzenetek néhány ezredmásodperces
 * ingadozása miatt nem ugrik vissza eggyel, amíg a hely legfeljebb `SETTLE_S`-sel van a sor kezdete előtt.
 */
const SETTLE_S = 0.2;
export function lineAt(lines: readonly LyricLine[], pos: number, prev = -1): number {
  let lo = 0;
  let hi = lines.length;
  while (lo < hi) {
    const mid = (lo + hi) >> 1;
    if ((lines[mid]!.t ?? 0) <= pos) lo = mid + 1;
    else hi = mid;
  }
  const at = lo - 1;
  if (prev === at + 1 && prev < lines.length && (lines[prev]!.t ?? 0) - pos <= SETTLE_S) return prev;
  return at;
}

// ---- „Dalszöveg” kapcsoló: alapból ki (a Most szól nézet változatlan), a választás megmarad

export const STORAGE_NP_LYRICS = "aqulify_np_lyrics";
const listeners = new Set<() => void>();
let inMemory: boolean | null = null;

function readOn(): boolean {
  if (inMemory !== null) return inMemory;
  try {
    return localStorage.getItem(STORAGE_NP_LYRICS) === "1";
  } catch {
    return false;
  }
}

export function setLyricsOn(on: boolean): void {
  try {
    localStorage.setItem(STORAGE_NP_LYRICS, on ? "1" : "0");
    inMemory = null;
  } catch {
    inMemory = on; // privát mód: a munkamenet végéig él
  }
  for (const f of listeners) f();
}

export function useLyricsOn(): boolean {
  return useSyncExternalStore(
    (f) => {
      listeners.add(f);
      return () => listeners.delete(f);
    },
    readOn,
    readOn,
  );
}
