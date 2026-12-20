/**
 * K2, 3. lépés: a motorban tárolt mikrofon-kalibrációk (`mic_cal_*`, caps „mic_cal_store”) és a telefonos mikrofon
 * útvonal-próbája (`start_mic_path_test` → `mic_path_result`, caps „remote_mic”) a felületen.
 *
 * - Az igazság forrása a motor (`mic_cal_list`); a felület csak a legutóbbi listát tükrözi, és egyszerre egy
 *   módosítást küld (`inflight`), a legutóbb látott `rev`-vel (`base_rev`).
 * - Ütközés (`conflict`): a motor semmit nem ír; a következő friss lista alapján a felület vagy magától megismétli a
 *   műveletet (ha a mikrofon értékét senki nem módosította), vagy megkérdezi, melyik maradjon. Törlést soha nem
 *   ismétel meg magától.
 * - Öröklés nincs: a kötés csak a mikrofon saját kulcsára vonatkozik (`pc:<bemenet>` vagy a telefon `mic_key`-je); a
 *   felület nem küld `mic_keys`-t, és nem ír ki „átvéve” szöveget.
 * - Átköltöztetés: a böngészőben (`localStorage`, `aq_mic_cal_<mikrofon>`) tárolt kalibrációk egyszer a motorba kerülnek
 *   (`source: "migrated"`). A helyi kulcs csak az adott elem `mic_cal_saved` válasza után törlődik; hiba esetén megmarad.
 */
import { create } from "zustand";
import { useDspStore } from "@/store/dspStore";
import { micKeyFits, micKeyForInput, MIC_CAL_MAX_BYTES, PATH_TEST_TIMEOUT_MS } from "@/utils/remoteMic";
import { sendEngineMessage } from "@/ws/session";
import type {
  MicCalErrorMessage,
  MicCalItem,
  MicCalListMessage,
  MicCalSavedMessage,
  MicPathResultMessage,
} from "@/ws/protocol";

/** A böngészőben tárolt (régi) kalibráció kulcselőtagja – a `toolsStore` ugyanezt olvassa. */
export const LOCAL_CAL_PREFIX = "aq_mic_cal_";

/** Egy módosítás várakozási ideje; ennyi idő után a felület feladja a választ (a motor nem válaszolt). */
export const CAL_OP_TIMEOUT_MS = 8000;

/** Egy művelet legfeljebb ennyiszer ismétlődik magától ütközés után. */
const MAX_AUTO_RETRY = 2;

export type CalOp =
  | { kind: "bind"; micKey: string; calId: string | null; prev: string | null }
  | { kind: "rename"; micKey: string; name: string | null; prev: string | null }
  | {
      kind: "put";
      fileName: string;
      text?: string;
      points?: Array<{ freq: number; db: number }>;
      sensitivity?: number | null;
      angle?: 0 | 90 | null;
      /** kötés a mikrofonhoz (null: csak tárolás) */
      micKey: string | null;
      prev: string | null;
      migrated?: boolean;
    }
  | { kind: "delete"; id: string };

export interface CalConflict {
  op: CalOp;
  /** a gépen közben beállított érték felirata (fájlnév vagy név; null: nincs) */
  theirs: string | null;
  /** amit a felhasználó akar (fájlnév vagy név; null: törlés) */
  mine: string | null;
}

export interface LocalCal {
  micId: string;
  micKey: string;
  fileName: string;
  points: Array<{ freq: number; db: number }>;
  sensitivity: number | null;
  angle: 0 | 90 | null;
}

export interface MigrationState {
  /** none: nincs mit; offer: felajánlva; running: fut; done: kész; failed: legalább egy elem nem ment át */
  phase: "none" | "offer" | "running" | "done" | "failed";
  items: LocalCal[];
  index: number;
  migrated: number;
  failed: number;
  dismissed: boolean;
}

export interface MicCalNotice {
  kind: "saved" | "dup" | "deleteChanged";
  fileName?: string;
  /** a motor `serial_mismatch` figyelmeztetése (a fájl SERNO-ja eltér a mikrofonétól) */
  serialMismatch?: boolean;
  serial?: string | null;
}

export interface PathTestState {
  micKey: string;
  inputId: string;
  startedAt: number;
}

export interface MicStoreState {
  loaded: boolean;
  listPending: boolean;
  rev: number;
  items: MicCalItem[];
  bindings: Record<string, string>;
  names: Record<string, string>;

  busy: boolean;
  inflight: CalOp | null;
  error: { code: string; op?: string; detail?: string } | null;
  notice: MicCalNotice | null;
  conflict: CalConflict | null;
  migration: MigrationState;

  pathTest: PathTestState | null;
  /** a legutóbbi eredmény mikrofononként (csak a munkamenet idejére; a tartós állapot az `audio_devices`-ben van) */
  pathResults: Record<string, MicPathResultMessage>;
  /** a próba nem kapott választ (időtúllépés) */
  pathTimedOut: string | null;

  ingestServerMessage: (msg: { type: string }) => void;
  reset: () => void;
  requestList: () => void;
  bindCal: (micKey: string, calId: string | null) => boolean;
  renameMic: (micKey: string, name: string | null) => boolean;
  uploadCal: (micKey: string, file: { name: string; size: number; text: () => Promise<string> }) => Promise<void>;
  deleteCal: (id: string) => boolean;
  resolveConflict: (keepMine: boolean) => void;
  clearError: () => void;
  clearNotice: () => void;
  refreshMigrationOffer: () => void;
  startMigration: () => void;
  dismissMigration: () => void;
  startPathTest: (inputId: string, channel: "both" | "left" | "right", levelDb: number) => boolean;
  stopPathTest: () => void;
  clearPathTimeout: () => void;
}

const EMPTY_MIGRATION: MigrationState = {
  phase: "none",
  items: [],
  index: 0,
  migrated: 0,
  failed: 0,
  dismissed: false,
};

let opTimer: ReturnType<typeof setTimeout> | null = null;
let pathTimer: ReturnType<typeof setTimeout> | null = null;
let autoRetries = 0;
let migrationRetries = 0;
/** Átköltöztetés közben ütközött az elem: a következő friss lista után újra számoljuk és küldjük. */
let migrationRetryPending = false;

function clearOpTimer(): void {
  if (opTimer) clearTimeout(opTimer);
  opTimer = null;
}

function clearPathTimer(): void {
  if (pathTimer) clearTimeout(pathTimer);
  pathTimer = null;
}

/** A motor ezt a képességet adja (`state.caps`), ha a kalibrációtár van. */
export function hasMicCalStore(caps: readonly string[]): boolean {
  return caps.includes("mic_cal_store");
}

export function hasRemoteMicCap(caps: readonly string[]): boolean {
  return caps.includes("remote_mic");
}

/** A böngészőben tárolt, még át nem költöztetett kalibrációk (érvénytelen vagy sérült bejegyzés kimarad, de megmarad). */
export function scanLocalCals(): LocalCal[] {
  const out: LocalCal[] = [];
  try {
    for (let i = 0; i < localStorage.length; i++) {
      const key = localStorage.key(i);
      if (!key || !key.startsWith(LOCAL_CAL_PREFIX)) continue;
      const micId = key.slice(LOCAL_CAL_PREFIX.length) || "default";
      let obj: { fileName?: string; parsed?: { ok?: boolean; points?: unknown; sensitivity?: unknown; calAngle?: unknown; angle?: unknown } };
      try {
        obj = JSON.parse(localStorage.getItem(key) ?? "null");
      } catch {
        continue;
      }
      const parsed = obj?.parsed;
      if (!obj || typeof obj.fileName !== "string" || !obj.fileName || !parsed?.ok || !Array.isArray(parsed.points)) continue;
      const points = (parsed.points as Array<{ freq?: unknown; db?: unknown }>)
        .filter((p) => typeof p?.freq === "number" && typeof p?.db === "number")
        .map((p) => ({ freq: p.freq as number, db: p.db as number }));
      if (points.length < 3) continue;
      const rawAngle = parsed.calAngle ?? parsed.angle;
      out.push({
        micId,
        micKey: micKeyForInput(micId),
        fileName: obj.fileName,
        points,
        sensitivity: typeof parsed.sensitivity === "number" ? parsed.sensitivity : null,
        angle: rawAngle === 0 || rawAngle === 90 ? rawAngle : null,
      });
    }
  } catch {
    // localStorage nem érhető el: nincs mit költöztetni
  }
  return out.sort((a, b) => a.micId.localeCompare(b.micId));
}

function removeLocalCal(micId: string): void {
  try {
    localStorage.removeItem(LOCAL_CAL_PREFIX + micId);
  } catch {
    // figyelmen kívül hagyható
  }
}

function itemName(items: readonly MicCalItem[], id: string | null | undefined): string | null {
  if (!id) return null;
  return items.find((i) => i.id === id)?.file_name ?? null;
}

function listToState(m: MicCalListMessage) {
  const bindings: Record<string, string> = {};
  for (const b of Array.isArray(m.bindings) ? m.bindings : []) {
    if (b && typeof b.mic_key === "string" && typeof b.cal_id === "string") bindings[b.mic_key] = b.cal_id;
  }
  const names: Record<string, string> = {};
  for (const n of Array.isArray(m.names) ? m.names : []) {
    if (n && typeof n.mic_key === "string" && typeof n.name === "string") names[n.mic_key] = n.name;
  }
  return {
    rev: typeof m.rev === "number" ? m.rev : 0,
    items: Array.isArray(m.items) ? m.items : [],
    bindings,
    names,
  };
}

/** A művelet üzenete a megadott `rev`-vel. */
function opMessage(op: CalOp, rev: number): Parameters<typeof sendEngineMessage>[0] {
  switch (op.kind) {
    case "bind":
      return { type: "mic_cal_bind", mic_key: op.micKey, cal_id: op.calId, base_rev: rev };
    case "rename":
      return { type: "mic_cal_rename", mic_key: op.micKey, name: op.name, base_rev: rev };
    case "delete":
      return { type: "mic_cal_delete", id: op.id, base_rev: rev };
    case "put": {
      const m: Extract<Parameters<typeof sendEngineMessage>[0], { type: "mic_cal_put" }> = {
        type: "mic_cal_put",
        file_name: op.fileName,
      };
      if (op.text !== undefined) m.text = op.text;
      if (op.points) m.points = op.points;
      if (op.sensitivity !== null && op.sensitivity !== undefined && op.points) m.sensitivity_db = op.sensitivity;
      if (op.angle === 0 || op.angle === 90) m.angle = op.angle;
      if (op.migrated) m.source = "migrated";
      if (op.micKey) {
        m.bind_mic_key = op.micKey;
        m.base_rev = rev;
      }
      return m;
    }
  }
}

export const useMicStore = create<MicStoreState>((set, get) => {
  /** Elküldi a műveletet a legutóbbi `rev`-vel; hamis, ha nincs kapcsolat vagy a lista még nem érkezett meg. */
  const send = (op: CalOp): boolean => {
    const s = get();
    if (s.busy || !s.loaded) return false;
    const ok = sendEngineMessage(opMessage(op, s.rev));
    if (!ok) {
      set({ error: { code: "not_sent" } });
      return false;
    }
    set({ busy: true, inflight: op, error: null, notice: null });
    clearOpTimer();
    opTimer = setTimeout(() => {
      if (get().inflight === op) {
        set({ busy: false, inflight: null, error: { code: "timeout" } });
        if (get().migration.phase === "running") failMigrationItem();
      }
    }, CAL_OP_TIMEOUT_MS);
    return true;
  };

  const finishOp = () => {
    clearOpTimer();
    autoRetries = 0;
    set({ busy: false, inflight: null });
  };

  /** A migráció következő eleme; a végén „done” vagy „failed”. */
  const migrateNext = () => {
    const st = get();
    const mig = st.migration;
    if (mig.phase !== "running") return;
    if (mig.index >= mig.items.length) {
      set({ migration: { ...mig, phase: mig.failed > 0 ? "failed" : "done" } });
      return;
    }
    const item = mig.items[mig.index]!;
    // Ha a mikrofonnak a motorban már van saját kötése, azt nem írjuk felül: a kalibráció csak eltárolódik.
    const alreadyBound = Boolean(st.bindings[item.micKey]);
    const bindKey = !alreadyBound && micKeyFits(item.micKey) ? item.micKey : null;
    const op: CalOp = {
      kind: "put",
      fileName: item.fileName,
      points: item.points,
      sensitivity: item.sensitivity,
      angle: item.angle,
      micKey: bindKey,
      prev: st.bindings[item.micKey] ?? null,
      migrated: true,
    };
    if (!send(op)) failMigrationItem();
  };

  const failMigrationItem = () => {
    const mig = get().migration;
    if (mig.phase !== "running") return;
    migrationRetries = 0;
    set({ migration: { ...mig, index: mig.index + 1, failed: mig.failed + 1 } });
    migrateNext();
  };

  const migrationItemDone = () => {
    const mig = get().migration;
    if (mig.phase !== "running") return;
    const item = mig.items[mig.index];
    if (item) removeLocalCal(item.micId);
    migrationRetries = 0;
    set({ migration: { ...mig, index: mig.index + 1, migrated: mig.migrated + 1 } });
    migrateNext();
  };

  /** A friss lista alapján dönt egy ütközött műveletről (a motor a hiba után azonnal friss listát küld). */
  const resolveAfterConflict = (op: CalOp) => {
    const s = get();
    if (op.kind === "delete") {
      // Törlést nem ismétlünk meg magunktól: a lista megváltozott, a felhasználó dönt újra
      set({ notice: { kind: "deleteChanged" } });
      return;
    }
    // Az érték, amit a gépen most a mikrofonhoz kötve látunk (put kötés nélkül: nincs mit összevetni)
    const theirsValue: string | null =
      op.kind === "rename" ? (s.names[op.micKey] ?? null) : op.micKey ? (s.bindings[op.micKey] ?? null) : null;
    const retry = (next: CalOp) => {
      if (autoRetries < MAX_AUTO_RETRY) {
        autoRetries++;
        send(next);
      } else set({ error: { code: "conflict", op: `mic_cal_${op.kind}` } });
    };
    if (op.kind === "put") {
      if (!op.micKey || theirsValue === op.prev) return retry({ ...op, prev: theirsValue });
      set({ conflict: { op, theirs: itemName(s.items, theirsValue), mine: op.fileName } });
      return;
    }
    const mineValue = op.kind === "bind" ? op.calId : op.name;
    if (theirsValue === mineValue) return; // közben ugyanezt állították be
    // Ha a mikrofon értékét senki nem változtatta, az ütközést más mikrofon módosítása okozta: megismételhető
    if (theirsValue === op.prev) return retry({ ...op, prev: theirsValue });
    const label = (v: string | null) => (op.kind === "rename" ? v : itemName(s.items, v));
    set({ conflict: { op, theirs: label(theirsValue), mine: label(mineValue) } });
  };

  let conflictOp: CalOp | null = null;

  return {
    loaded: false,
    listPending: false,
    rev: 0,
    items: [],
    bindings: {},
    names: {},
    busy: false,
    inflight: null,
    error: null,
    notice: null,
    conflict: null,
    migration: EMPTY_MIGRATION,
    pathTest: null,
    pathResults: {},
    pathTimedOut: null,

    ingestServerMessage: (msg) => {
      if (msg.type === "state") {
        // A képesség a `state.caps`-ban van: az első `state` után egyszer lekérjük a listát
        const caps = (msg as { caps?: unknown }).caps;
        if (Array.isArray(caps) && hasMicCalStore(caps as string[]) && !get().loaded && !get().listPending) get().requestList();
        return;
      }

      if (msg.type === "mic_cal_list") {
        const m = msg as MicCalListMessage;
        const next = listToState(m);
        const prevLoaded = get().loaded;
        set({ ...next, loaded: true, listPending: false });
        // Átköltöztetés közben ütközött elem: a friss állapotból újra számoljuk
        if (migrationRetryPending) {
          migrationRetryPending = false;
          migrateNext();
          return;
        }
        // Félbe maradt ütközés: a friss listából döntünk
        if (conflictOp) {
          const op = conflictOp;
          conflictOp = null;
          resolveAfterConflict(op);
          if (!prevLoaded) get().refreshMigrationOffer();
          return;
        }
        const op = get().inflight;
        if (op && op.kind !== "put") {
          const done =
            op.kind === "bind"
              ? (next.bindings[op.micKey] ?? null) === op.calId
              : op.kind === "rename"
                ? (next.names[op.micKey] ?? null) === op.name
                : !next.items.some((i) => i.id === op.id);
          if (done) finishOp();
        }
        if (!prevLoaded) get().refreshMigrationOffer();
        return;
      }

      if (msg.type === "mic_cal_saved") {
        const m = msg as MicCalSavedMessage;
        const op = get().inflight;
        if (!op || op.kind !== "put") return;
        set({
          rev: typeof m.rev === "number" ? m.rev : get().rev,
          notice: {
            kind: m.dup ? "dup" : "saved",
            fileName: m.file_name,
            serialMismatch: Array.isArray(m.warnings) && m.warnings.includes("serial_mismatch"),
            serial: m.serial ?? null,
          },
        });
        finishOp();
        if (get().migration.phase === "running") migrationItemDone();
        return;
      }

      if (msg.type === "mic_cal_error") {
        const m = msg as MicCalErrorMessage;
        const op = get().inflight;
        if (m.error === "conflict" && op) {
          clearOpTimer();
          set({ busy: false, inflight: null });
          const mig = get().migration;
          if (mig.phase === "running") {
            // Az átköltöztetés additív: a friss lista alapján újra számolja az elemet (legfeljebb háromszor)
            if (migrationRetries < 3) {
              migrationRetries++;
              migrationRetryPending = true; // a friss lista már úton van; megérkezése után ismétlünk
            } else failMigrationItem();
            return;
          }
          conflictOp = op;
          return;
        }
        if (op) {
          finishOp();
          if (get().migration.phase === "running") {
            set({ error: { code: m.error, op: m.op, detail: m.detail } });
            failMigrationItem();
            return;
          }
        }
        set({ error: { code: m.error, op: m.op, detail: m.detail }, listPending: false });
        return;
      }

      if (msg.type === "mic_path_result") {
        const m = msg as MicPathResultMessage;
        clearPathTimer();
        set((prev) => ({
          pathTest: null,
          pathTimedOut: null,
          pathResults: { ...prev.pathResults, [m.mic_key]: m },
        }));
        return;
      }
    },

    reset: () => {
      clearOpTimer();
      clearPathTimer();
      conflictOp = null;
      migrationRetryPending = false;
      autoRetries = 0;
      migrationRetries = 0;
      set({
        loaded: false,
        listPending: false,
        rev: 0,
        items: [],
        bindings: {},
        names: {},
        busy: false,
        inflight: null,
        error: null,
        notice: null,
        conflict: null,
        migration: { ...EMPTY_MIGRATION },
        pathTest: null,
        pathTimedOut: null,
      });
    },

    requestList: () => {
      if (sendEngineMessage({ type: "mic_cal_list" })) set({ listPending: true });
    },

    bindCal: (micKey, calId) => {
      const s = get();
      const prev = s.bindings[micKey] ?? null;
      if (prev === calId) return true;
      autoRetries = 0;
      return send({ kind: "bind", micKey, calId, prev });
    },

    renameMic: (micKey, name) => {
      const s = get();
      const clean = name === null ? null : name.trim();
      if (clean !== null && (clean.length === 0 || [...clean].length > 60)) {
        set({ error: { code: "invalid", op: "mic_cal_rename", detail: "name" } });
        return false;
      }
      const prev = s.names[micKey] ?? null;
      if (prev === clean) return true;
      autoRetries = 0;
      return send({ kind: "rename", micKey, name: clean, prev });
    },

    uploadCal: async (micKey, file) => {
      if (file.size > MIC_CAL_MAX_BYTES) {
        set({ error: { code: "too_large", op: "mic_cal_put" } });
        return;
      }
      let text: string;
      try {
        text = await file.text();
      } catch {
        set({ error: { code: "read_failed", op: "mic_cal_put" } });
        return;
      }
      const s = get();
      autoRetries = 0;
      send({ kind: "put", fileName: file.name, text, micKey: micKeyFits(micKey) ? micKey : null, prev: s.bindings[micKey] ?? null });
    },

    deleteCal: (id) => {
      autoRetries = 0;
      return send({ kind: "delete", id });
    },

    resolveConflict: (keepMine) => {
      const c = get().conflict;
      if (!c) return;
      set({ conflict: null });
      if (!keepMine) return;
      autoRetries = 0;
      send(c.op);
    },

    clearError: () => set({ error: null }),
    clearNotice: () => set({ notice: null }),

    refreshMigrationOffer: () => {
      const s = get();
      if (!s.loaded || s.migration.phase === "running") return;
      const items = scanLocalCals();
      if (items.length === 0) {
        set({ migration: { ...s.migration, phase: s.migration.phase === "done" ? "done" : "none", items: [] } });
        return;
      }
      if (s.migration.dismissed) return;
      set({ migration: { ...s.migration, phase: "offer", items, index: 0 } });
    },

    startMigration: () => {
      const s = get();
      if (!s.loaded || s.busy || s.migration.phase === "running") return;
      const items = scanLocalCals();
      if (items.length === 0) {
        set({ migration: { ...EMPTY_MIGRATION } });
        return;
      }
      migrationRetries = 0;
      set({ migration: { phase: "running", items, index: 0, migrated: 0, failed: 0, dismissed: false } });
      migrateNext();
    },

    dismissMigration: () => {
      const m = get().migration;
      set({ migration: { ...m, phase: m.phase === "offer" ? "none" : m.phase, dismissed: true } });
    },

    startPathTest: (inputId, channel, levelDb) => {
      if (get().pathTest) return false;
      const ok = sendEngineMessage({ type: "start_mic_path_test", input_device: inputId, channel, level_db: levelDb });
      if (!ok) return false;
      const micKey = micKeyForInput(inputId);
      set({ pathTest: { micKey, inputId, startedAt: Date.now() }, pathTimedOut: null });
      clearPathTimer();
      pathTimer = setTimeout(() => {
        if (get().pathTest?.micKey === micKey) set({ pathTest: null, pathTimedOut: micKey });
      }, PATH_TEST_TIMEOUT_MS);
      return true;
    },

    stopPathTest: () => {
      if (!get().pathTest) return;
      sendEngineMessage({ type: "stop_measurement" });
    },

    clearPathTimeout: () => set({ pathTimedOut: null }),
  };
});

/** A `dspStore` képességlistájából: van-e kalibrációtár ezen a motoron. */
export function micCalStoreAvailable(): boolean {
  return hasMicCalStore(useDspStore.getState().caps);
}

/** A kiválasztott mikrofon saját kötése (calId) a legutóbbi listából, vagy null. */
export function boundCalFor(micKey: string): MicCalItem | null {
  const s = useMicStore.getState();
  const id = s.bindings[micKey];
  return id ? (s.items.find((i) => i.id === id) ?? null) : null;
}
