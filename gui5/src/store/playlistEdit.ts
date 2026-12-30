import { useDspStore } from "@/store/dspStore";
import { sendPlaylistUndo, usePlayerStore, type QueueItem } from "@/store/playerStore";
import { clearSelection, itemTarget, PLAYLIST_EDIT_CAP, useLibrarySelection, type LibraryTarget } from "@/store/libraryTargets";
import { sendEngineMessage } from "@/ws/session";

/**
 * A megnyitott lista szerkesztése. Új motorral (caps „playlist_edit”) a sorszámos műveletek viszik a lista `rev`-jét:
 * ha közben más (például a telefon) változtatott rajta, a motor nem nyúl hozzá, és a felület újra lekéri.
 */

/** Egy elem a szerkesztőben. A nem elérhető és a telefonról jött elem is kijelölhető, de csak törölni és mozgatni lehet. */
export interface ListRow extends LibraryTarget {
  key: string;
  live: boolean;
}

/** Ennyi után a válasz nélkül maradt szerkesztés nem tartja fel a következőt. */
export const EDIT_TIMEOUT_MS = 3000;

/** A telefonról jött elem: hogy most elérhető-e, az a telefon kapcsolatán múlik, nem azon, hogy megvan-e a fájl. */
export const onPhone = (item: QueueItem): boolean => item.id.startsWith("p_");
/** Hiányzó fájl. A telefonon lévő elem nem az: azt a „Hiányzók törlése” nem viheti el. */
export const isMissing = (item: QueueItem): boolean => item.available === false && !onPhone(item);

/** A sorok kulcsa: az azonosító és hogy hányadik ilyen a listában. Így egy kétszer szereplő szám két külön elem. */
export function listRows(items: readonly QueueItem[]): ListRow[] {
  const seen = new Map<string, number>();
  return items.map((it) => {
    const n = seen.get(it.id) ?? 0;
    seen.set(it.id, n + 1);
    const t = itemTarget(it);
    return { kind: it.kind === "video" || it.id.startsWith("v_") ? "video" : "track", id: it.id, title: it.title, key: `${it.id}#${n}`, live: t !== null };
  });
}

/** Régi motor: egyszerre egy elemet mozgat, és a `to` a mozgatás utáni hely. Ugyanaz a végeredmény lépésekben. */
export function singleMoves(size: number, indices: readonly number[], before: number): Array<{ from: number; to: number }> {
  const picked = new Set(indices);
  const now = Array.from({ length: size }, (_, i) => i);
  const goal = [...now.filter((i) => i < before && !picked.has(i)), ...now.filter((i) => picked.has(i)), ...now.filter((i) => i >= before && !picked.has(i))];
  const out: Array<{ from: number; to: number }> = [];
  const put = (id: number) => {
    const from = now.indexOf(id), to = goal.indexOf(id);
    if (from === to) return;
    now.splice(from, 1);
    now.splice(to, 0, id);
    out.push({ from, to });
  };
  // A lefelé menőket hátulról, a felfelé menőket elölről kell a helyükre tenni: így a már kész rész nem csúszik el
  const order = now.filter((i) => picked.has(i));
  for (const id of order.filter((i) => i < before).reverse()) put(id);
  for (const id of order.filter((i) => i >= before)) put(id);
  return out;
}

const edit = () => useDspStore.getState().caps.includes(PLAYLIST_EDIT_CAP);

/** Szerkeszthető-e most: amíg az előző válasza nem jött meg, a sorszámok és a változatszám még a régiek. */
function ready(): boolean {
  const p = usePlayerStore.getState().listEditPending;
  return !p || Date.now() - p.at > EDIT_TIMEOUT_MS;
}
const begin = (left: number, done?: (items: readonly QueueItem[]) => void) => usePlayerStore.setState({ listEditPending: { left, at: Date.now(), done } });

/**
 * Az elemek a `before` sorszámú elé kerülnek (a mozgatás előtti sorszám; a lista hossza: a vége). Hamis, ha nem ment ki
 * semmi. A kijelölés a mozgatott elemekkel megy: kétszer szereplő számnál a kulcs a mozgatás után a másik példányé lenne.
 */
export function moveListItems(indices: readonly number[], before: number): boolean {
  const list = usePlayerStore.getState().currentPlaylist;
  if (!list || indices.length === 0 || !ready()) return false;
  const sorted = [...new Set(indices)].sort((a, b) => a - b);
  const inPlace = sorted.every((x, i) => x === sorted[0]! + i) && before >= sorted[0]! && before <= sorted[sorted.length - 1]! + 1;
  if (inPlace) return false;
  const scope = `list:${list.id}`, sel = useLibrarySelection.getState();
  const rows = listRows(list.items);
  const picked = sel.scope === scope ? new Set(rows.flatMap((r, i) => (sel.keys.has(r.key) ? [i] : []))) : null;
  const moving = new Set(sorted);
  const order = [...rows.keys()];
  const after = [...order.filter((i) => i < before && !moving.has(i)), ...sorted, ...order.filter((i) => i >= before && !moving.has(i))];
  const follow = picked?.size
    ? (items: readonly QueueItem[]) => {
        const now = listRows(items);
        if (useLibrarySelection.getState().scope !== scope) return;
        useLibrarySelection.setState({ keys: new Set(after.flatMap((old, i) => (picked.has(old) && now[i] ? [now[i].key] : []))), from: null });
      }
    : undefined;
  if (edit()) {
    begin(1, follow);
    sendEngineMessage({ type: "playlist_move", id: list.id, indices: sorted, before, ...(list.rev === undefined ? {} : { rev: list.rev }) });
  } else {
    const steps = singleMoves(list.items.length, sorted, before);
    begin(steps.length, follow);
    for (const m of steps) sendEngineMessage({ type: "playlist_move", id: list.id, ...m });
  }
  return true;
}

/**
 * Törlés a listából; a visszajelzés (visszavonással) a motor válasza után jelenik meg. A kijelölés mindig megszűnik:
 * kétszer szereplő számnál a megmaradt példány örökölné, és a következő Delete azt is törölné.
 */
export function removeListItems(indices: readonly number[]): boolean {
  const list = usePlayerStore.getState().currentPlaylist;
  if (!list || indices.length === 0 || !ready()) return false;
  const sorted = [...new Set(indices)].sort((a, b) => a - b);
  clearSelection();
  begin(1);
  usePlayerStore.setState({ listRemovePending: { id: list.id, count: sorted.length } });
  sendEngineMessage({ type: "playlist_remove", id: list.id, indices: sorted, ...(edit() && list.rev !== undefined ? { rev: list.rev } : {}) });
  return true;
}

/** Az utolsó változás visszavonása; hamis, ha a motor szerint nincs mit. */
export function undoListChange(): boolean {
  const list = usePlayerStore.getState().currentPlaylist;
  if (!list?.undo || !ready()) return false;
  clearSelection();
  begin(1);
  sendPlaylistUndo(list.id, list.undo.step);
  return true;
}
