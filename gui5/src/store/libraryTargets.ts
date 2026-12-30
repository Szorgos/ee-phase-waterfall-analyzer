import { create } from "zustand";

import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";

import type { LibrarySource } from "@/ws/protocol";
import { sendEngineMessage } from "@/ws/session";

/** A motor egy üzenetben több forrást is elfogad: mappák almappákkal és filmekkel, film a listában, visszavonás. */
export const PLAYLIST_EDIT_CAP = "playlist_edit";

/** Amire a Zenetár menüje és kijelölése hat. A darabszám csak a mappánál jön a motortól. */
export interface LibraryTarget {
  kind: "track" | "album" | "folder" | "video";
  id: string;
  title: string;
  tracks?: number;
  films?: number;
  /** Több film egy elemként (sorozat, egy mappa filmjei): ezek mennek ki az `id` helyett */
  ids?: string[];
  /** Saját kulcs ott, ahol ugyanaz az elem többször is szerepelhet (lejátszási lista) */
  key?: string;
}

/**
 * Egy lista- vagy sorelem mint cél. A telefonról érkezett (`p_`) és a nem elérhető tétel nem adható tovább: annak nincs
 * zenetári azonosítója, amit a motor feloldhatna.
 */
export function itemTarget(item: { id: string; title: string; available?: boolean }): LibraryTarget | null {
  if (item.id.startsWith("p_") || item.available === false) return null;
  return { kind: item.id.startsWith("v_") ? "video" : "track", id: item.id, title: item.title };
}

export const targetKey = (t: LibraryTarget): string => t.key ?? `${t.kind}:${t.id}`;
const rich = () => useDspStore.getState().caps.includes(PLAYLIST_EDIT_CAP);

/** Számok és filmek száma a kijelölésben (album számai nem ismertek: akkor null). */
export function targetCounts(targets: readonly LibraryTarget[]): { tracks: number; films: number } | null {
  let tracks = 0, films = 0;
  for (const t of targets) {
    if (t.kind === "track") tracks++;
    else if (t.kind === "video") films += t.ids?.length ?? 1;
    else if (t.kind === "folder" && typeof t.tracks === "number") { tracks += t.tracks; films += t.films ?? 0; }
    else return null;
  }
  return { tracks, films };
}

type OldSource = { source: "tracks" | "videos"; ids: string[] } | { source: "album" | "folder"; id: string };

/** A régi motor egyszerre egy forrást ért: az egymás utáni számok és filmek egy üzenetbe kerülnek. */
export function oldSources(targets: readonly LibraryTarget[]): OldSource[] {
  const out: OldSource[] = [];
  for (const t of targets) {
    if (t.kind === "album" || t.kind === "folder") { out.push({ source: t.kind, id: t.id }); continue; }
    const source = t.kind === "video" ? "videos" : "tracks";
    const last = out[out.length - 1];
    const ids = t.ids ?? [t.id];
    if (last && "ids" in last && last.source === source) last.ids.push(...ids);
    else out.push({ source, ids: [...ids] });
  }
  return out;
}

/**
 * Az új motornak: ugyanez egy üzenetben, a mappa az almappáival és a filmjeivel együtt. Az egymás utáni albumok és mappák is
 * egy forrásba kerülnek: a motor üzenetenként legfeljebb 1000 forrást olvas, a többit szó nélkül elhagyná.
 */
export function newSources(targets: readonly LibraryTarget[]): LibrarySource[] {
  const out: LibrarySource[] = [];
  for (const s of oldSources(targets)) {
    const last = out[out.length - 1];
    if ("ids" in s || last?.source !== s.source) out.push(s.source === "folder" ? { ...s, deep: true, films: true } : { ...s });
    else if (last.ids) last.ids.push(s.id);
    else { last.ids = [last.id!, s.id]; delete last.id; }
  }
  return out;
}

/** Elindítható-e: a régi motor a csak filmes mappából nem ad semmit. */
export function canPlay(targets: readonly LibraryTarget[], caps: readonly string[]): boolean {
  return caps.includes(PLAYLIST_EDIT_CAP) || !targets.some((t) => t.kind === "folder" && !t.tracks && Boolean(t.films));
}

/** Listához adható-e: a régi motor meglévő listához csak számot vesz fel. */
export function canAddToList(targets: readonly LibraryTarget[], caps: readonly string[]): boolean {
  return caps.includes(PLAYLIST_EDIT_CAP) || targets.every((t) => t.kind === "track");
}

/** Új lista készíthető-e belőle: a régi motor egyetlen albumot vagy mappát is elfogad, a filmet nem. */
export function canCreateList(targets: readonly LibraryTarget[], caps: readonly string[]): boolean {
  return canAddToList(targets, caps) || (targets.length === 1 && targets[0]!.kind !== "video" && canPlay(targets, caps));
}

export function playTargets(targets: readonly LibraryTarget[], shuffle = false): void {
  if (targets.length === 0) return;
  sendEngineMessage({ type: "queue_shuffle", on: shuffle });
  if (rich()) { sendEngineMessage({ type: "queue_play", sources: newSources(targets) }); return; }
  oldSources(targets).forEach((s, i) =>
    sendEngineMessage(i === 0 ? { type: "queue_play", ...s } : { type: "queue_add", next: false, ...s }));
}

/** Sorba tétel; a „Sorba került” csak a motor válasza után jelenik meg (playerStore). */
export function queueTargets(targets: readonly LibraryTarget[], next: boolean): void {
  if (targets.length === 0) return;
  const { queueCount } = usePlayerStore.getState();
  usePlayerStore.setState({ queueAddPending: { left: rich() ? 1 : oldSources(targets).length, count: queueCount, failed: false } });
  if (rich()) sendEngineMessage({ type: "queue_add", next, sources: newSources(targets) });
  else {
    const list = oldSources(targets);
    // „Következőként”: mindegyik közvetlenül a szóló után kerül be, ezért hátulról előre
    for (const s of next ? list.reverse() : list) sendEngineMessage({ type: "queue_add", next, ...s });
  }
}

/** Meglévő listához; a „Hozzáadva” csak a motor válasza után jelenik meg (playerStore). */
export function addTargetsToList(list: { id: string; name: string }, targets: readonly LibraryTarget[]): void {
  if (targets.length === 0) return;
  usePlayerStore.setState({ listAddPending: { id: list.id, name: list.name } });
  if (rich()) sendEngineMessage({ type: "playlist_add", id: list.id, sources: newSources(targets), brief: true });
  else sendEngineMessage({ type: "playlist_add", id: list.id, source: "tracks", ids: targets.map((t) => t.id) });
}

export function createListFrom(name: string, targets: readonly LibraryTarget[]): void {
  const n = name.trim();
  if (!n) return;
  usePlayerStore.setState({ listAddPending: { id: null, name: n } });
  if (rich()) sendEngineMessage({ type: "playlist_create", name: n, sources: newSources(targets), brief: true });
  else {
    const one = targets.length === 1 ? targets[0]! : null;
    if (one && (one.kind === "album" || one.kind === "folder")) sendEngineMessage({ type: "playlist_create", name: n, source: one.kind, id: one.id });
    else sendEngineMessage({ type: "playlist_create", name: n, source: "tracks", ids: targets.map((t) => t.id) });
  }
}

/** Az „Új lista…” névkérője: a menü bezáródik, ezért a kérés külön él. */
export const useNewListPrompt = create<{ targets: readonly LibraryTarget[] | null; done?: () => void }>(() => ({ targets: null }));

/* ---- Kijelölés ---- */

interface SelectionState {
  /** Melyik lista elemei vannak kijelölve (pl. egy mappa); "" = nincs kijelölés mód */
  scope: string;
  keys: ReadonlySet<string>;
  /** A Shift + kattintás tartománya innen indul */
  from: string | null;
}

export const useLibrarySelection = create<SelectionState>(() => ({ scope: "", keys: new Set(), from: null }));

export const clearSelection = (): void => useLibrarySelection.setState({ scope: "", keys: new Set(), from: null });

/** Kijelölés mód üresen (a „Kijelölés” gomb): innen a sima kattintás is jelöl. */
export const startSelection = (scope: string): void => useLibrarySelection.setState({ scope, keys: new Set(), from: null });

/** Egy elem ki- vagy bejelölése; más lista kijelölése ilyenkor megszűnik. */
export function toggleSelected(scope: string, key: string): void {
  useLibrarySelection.setState((s) => {
    const keys = new Set(s.scope === scope ? s.keys : []);
    if (!keys.delete(key)) keys.add(key);
    return keys.size > 0 ? { scope, keys, from: key } : { scope: "", keys, from: null };
  });
}

/** Az utoljára jelölt elemtől eddig minden, a képernyő sorrendjében; a korábban kijelöltek megmaradnak. */
export function selectRange(scope: string, key: string, order: readonly string[]): void {
  useLibrarySelection.setState((s) => {
    const same = s.scope === scope;
    const a = same && s.from ? order.indexOf(s.from) : -1;
    const b = order.indexOf(key);
    if (b < 0) return {};
    const keys = new Set(same ? s.keys : []);
    for (const k of a < 0 ? [key] : order.slice(Math.min(a, b), Math.max(a, b) + 1)) keys.add(k);
    return { scope, keys, from: a < 0 ? key : s.from };
  });
}
