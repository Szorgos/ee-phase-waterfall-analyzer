/**
 * Visszavonás / újra: korlátos előzménylista megváltoztathatatlan állapotokra (React nélkül).
 * - `historyPush`: új állapot; az azonos kulcsú, gyorsan egymást követő lépések (pl. csúszka húzása) egy lépésnek
 *   számítanak.
 * - `historyReplace` + `historyCommitFrom`: folyamatos művelet (pont húzása) közben az állapot az előzmény bővítése
 *   nélkül változik, a végén egyetlen lépésként kerül be.
 */
export interface History<T> {
  past: T[];
  present: T;
  future: T[];
  lastKey: string | null;
  lastAt: number;
}

export const HISTORY_LIMIT = 100;
/** Ennyi ms-on belül az azonos kulcsú lépések összevonódnak. */
export const HISTORY_COALESCE_MS = 800;

export function historyInit<T>(present: T): History<T> {
  return { past: [], present, future: [], lastKey: null, lastAt: 0 };
}

export function historyPush<T>(h: History<T>, next: T, key: string | null = null, now = Date.now()): History<T> {
  if (Object.is(next, h.present)) return h;
  if (key !== null && key === h.lastKey && now - h.lastAt < HISTORY_COALESCE_MS && h.past.length > 0) {
    return { ...h, present: next, future: [], lastAt: now };
  }
  return {
    past: [...h.past, h.present].slice(-HISTORY_LIMIT),
    present: next,
    future: [],
    lastKey: key,
    lastAt: now,
  };
}

/** Az állapot cseréje az előzmény bővítése nélkül (folyamatos művelet közben). */
export function historyReplace<T>(h: History<T>, next: T): History<T> {
  return { ...h, present: next };
}

/** Folyamatos művelet vége: ha az állapot változott a `before`-hoz képest, egy visszavonható lépés lesz belőle. */
export function historyCommitFrom<T>(h: History<T>, before: T): History<T> {
  if (Object.is(before, h.present)) return h;
  return { past: [...h.past, before].slice(-HISTORY_LIMIT), present: h.present, future: [], lastKey: null, lastAt: 0 };
}

export function historyUndo<T>(h: History<T>): History<T> {
  if (h.past.length === 0) return h;
  return {
    past: h.past.slice(0, -1),
    present: h.past[h.past.length - 1]!,
    future: [h.present, ...h.future],
    lastKey: null,
    lastAt: 0,
  };
}

export function historyRedo<T>(h: History<T>): History<T> {
  if (h.future.length === 0) return h;
  return {
    past: [...h.past, h.present].slice(-HISTORY_LIMIT),
    present: h.future[0]!,
    future: h.future.slice(1),
    lastKey: null,
    lastAt: 0,
  };
}
