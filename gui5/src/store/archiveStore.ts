/**
 * Mérések tára: a lista, a két kijelölt mérés és a görbéik. Az adat a motoré; itt csak a legutóbb kapott lista és a már
 * lekért görbék vannak. A görbék egyenként jönnek, hogy hosszú listánál se terheljük a motort.
 */
import { create } from "zustand";
import { byDate, cleanName, hasArchiveCap, type ArchiveCurve, type ArchiveItem } from "@/dsp/measurementArchive";
import { useDspStore } from "@/store/dspStore";
import type { ClientMessage, MeasurementArchiveCurveMessage, MeasurementArchiveErrorMessage, MeasurementArchiveMessage, MeasurementPointsUpdatedMessage, MeasurementResultMessage, ServerMessage } from "@/ws/protocol";
import { sendEngineMessage } from "@/ws/session";

export type ArchiveOp = "list" | "save" | "open" | "rename" | "delete" | "curve";
export interface ArchiveError {
  op: ArchiveOp | string;
  id: string | null;
  code: string;
}

interface ArchiveState {
  loaded: boolean;
  items: ArchiveItem[];
  totalBytes: number;
  currentId: string | null;
  /** `null`: a görbét nem lehetett kiolvasni. */
  curves: Record<string, ArchiveCurve | null>;
  a: string | null;
  b: string | null;
  query: string;
  /** A megnyitás alatt álló mérés. */
  opening: string | null;
  error: ArchiveError | null;
  requestList: () => void;
  setQuery: (query: string) => void;
  toggle: (id: string) => void;
  swap: () => void;
  open: (id: string) => void;
  /** A mostani mérés a tárba kerül, ha még nincs ott; a motor nem dupláz. */
  keepCurrent: () => void;
  rename: (id: string, name: string) => void;
  remove: (id: string) => void;
  clearError: () => void;
  ingestServerMessage: (msg: ServerMessage) => void;
  onDisconnected: () => void;
}

type ArchiveRequest = Extract<ClientMessage, { type: `measurement_archive_${string}` }>;
const send = (msg: ArchiveRequest) => sendEngineMessage(msg);

let waiting: string | null = null;
let timer: ReturnType<typeof setTimeout> | null = null;
const CURVE_TIMEOUT_MS = 15000;

export const useArchiveStore = create<ArchiveState>((set, get) => {
  /** A következő hiányzó görbe: előbb a kijelöltek, aztán a lista sorrendjében. */
  const nextCurve = () => {
    if (waiting) return;
    const { items, curves, a, b } = get();
    const missing = [a, b, ...items.map((i) => i.id)].find((id) => id !== null && !(id in curves) && items.some((i) => i.id === id && !i.broken));
    if (!missing) return;
    if (!send({ type: "measurement_archive_curve", id: missing, req: missing })) return;
    waiting = missing;
    timer = setTimeout(() => gotCurve(missing, null), CURVE_TIMEOUT_MS);
  };
  const gotCurve = (id: string, curve: ArchiveCurve | null) => {
    if (waiting === id) {
      waiting = null;
      if (timer) clearTimeout(timer);
      timer = null;
    }
    set((s) => ({ curves: { ...s.curves, [id]: curve } }));
    nextCurve();
  };
  const ask = (op: ArchiveOp, id: string | null, msg: ArchiveRequest) => {
    set({ error: send(msg) ? null : { op, id, code: "NOT_SENT" } });
  };
  return {
    loaded: false,
    items: [],
    totalBytes: 0,
    currentId: null,
    curves: {},
    a: null,
    b: null,
    query: "",
    opening: null,
    error: null,
    requestList: () => {
      if (hasArchiveCap(useDspStore.getState().caps)) send({ type: "measurement_archive_list" });
    },
    setQuery: (query) => set({ query }),
    toggle: (id) => {
      const { a, b } = get();
      if (a === id) set({ a: b, b: null });
      else if (b === id) set({ b: null });
      else if (!a) set({ a: id });
      else set({ b: id });
      nextCurve();
    },
    swap: () => set((s) => ({ a: s.b, b: s.a })),
    open: (id) => {
      ask("open", id, { type: "measurement_archive_open", id });
      if (!get().error) set({ opening: id });
    },
    keepCurrent: () => {
      if (hasArchiveCap(useDspStore.getState().caps)) send({ type: "measurement_archive_save" });
    },
    rename: (id, name) => ask("rename", id, { type: "measurement_archive_rename", id, name: cleanName(name) }),
    remove: (id) => ask("delete", id, { type: "measurement_archive_delete", id }),
    clearError: () => set({ error: null }),
    ingestServerMessage: (raw) => {
      const type = (raw as { type: string }).type;
      if (type === "measurement_archive") {
        const m = raw as MeasurementArchiveMessage;
        if (!Array.isArray(m.items)) return;
        const items = m.items.filter((i) => typeof i.id === "string" && i.id !== "").sort(byDate);
        const old = new Map(get().items.map((i) => [i.id, i]));
        const has = (id: string | null) => id !== null && items.some((i) => i.id === id);
        set((s) => {
          // Ami változott (új pont, frissített mérés), annak a görbéjét újra kell kérni
          const curves = Object.fromEntries(
            Object.entries(s.curves).filter(([id]) => {
              const now = items.find((i) => i.id === id);
              const was = old.get(id);
              return now && was && now.points === was.points && now.saved_at === was.saved_at && now.bytes === was.bytes;
            })
          );
          let a = has(s.a) ? s.a : null;
          let b = has(s.b) ? s.b : null;
          // Amíg nem volt mit összevetni, a két legújabb mérés áll szemben: a régebbi az A
          const usable = (list: readonly ArchiveItem[]) => list.filter((i) => !i.broken);
          if ((!s.loaded && !a && !b) || (usable(s.items).length < 2 && usable(items).length > usable(s.items).length)) {
            const ok = usable(items);
            b = ok[1] ? ok[0]!.id : null;
            a = ok[1]?.id ?? ok[0]?.id ?? null;
          } else if (!a && b) [a, b] = [b, null];
          return { loaded: true, items, curves, a, b, totalBytes: m.total_bytes ?? 0, currentId: m.current_id ?? null, opening: s.opening && s.opening === m.current_id ? null : s.opening };
        });
        nextCurve();
      } else if (type === "measurement_result") {
        // Új mérésnek még nincs azonosítója: a tárban lévő régi többé nem a megnyitott
        set({ currentId: (raw as MeasurementResultMessage).archive_id ?? null });
      } else if (type === "measurement_points_updated" && (raw as MeasurementPointsUpdatedMessage).point_count === 0) {
        set({ currentId: null });
      } else if (type === "measurement_archive_curve") {
        const m = raw as MeasurementArchiveCurveMessage;
        const ok = Array.isArray(m.freq) && Array.isArray(m.avg_db) && m.freq.length > 1 && m.avg_db.length === m.freq.length;
        gotCurve(m.id, ok ? { freq: m.freq, avg_db: m.avg_db, left_db: m.left_db ?? null, right_db: m.right_db ?? null, ...(m.decay ? { decay: m.decay } : {}) } : null);
      } else if (type === "measurement_archive_error") {
        const m = raw as MeasurementArchiveErrorMessage;
        if (m.op === "curve" && m.id) {
          gotCurve(m.id, null);
          return;
        }
        set({ error: { op: m.op ?? "", id: m.id ?? null, code: m.error ?? "FAILED" }, opening: null });
      }
    },
    onDisconnected: () => {
      waiting = null;
      if (timer) clearTimeout(timer);
      timer = null;
      set({ loaded: false, opening: null });
    },
  };
});
