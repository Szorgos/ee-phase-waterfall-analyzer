/**
 * A „Feldolgozott / Eredeti” váltás átmenete a grafikonon: a fő görbe a 0 dB-es vonalra simul, majd vissza.
 * Tiszta, DOM-mentes számítás; az időt a rajzoló adja (a képkocka időbélyege, ms).
 */

export const FLATTEN_MS = 250;

export interface FlattenState {
  /** Kisimultság az átmenet elején és végén: 0 = a beállított görbe, 1 = a 0 dB-es vonal. */
  from: number;
  to: 0 | 1;
  startMs: number;
  /** Aminek a változásánál nincs átmenet (a modul be- vagy kikapcsolása, a motor állapotának megérkezése). */
  scope: string;
}

/** A kisimultság az adott pillanatban, lassulva (köbös); az átmenet előtt a kezdő-, utána pontosan a végérték. */
export function flattenAt(s: FlattenState, nowMs: number): number {
  const p = (nowMs - s.startMs) / FLATTEN_MS;
  if (p >= 1) return s.to;
  if (!(p > 0)) return s.from;
  return s.from + (s.to - s.from) * (1 - Math.pow(1 - p, 3));
}

export function flattenRunning(s: FlattenState, nowMs: number): boolean {
  return s.from !== s.to && nowMs - s.startMs < FLATTEN_MS;
}

/**
 * Az állapot a mostani állás szerint. Félúton megfordítva onnan indul, ahol a görbe éppen áll. Előzmény nélkül (első
 * rajz, takarásból visszatérő ablak), más `scope`-nál és `animate: false` mellett azonnal a végállapot.
 */
export function nextFlatten(
  prev: FlattenState | null,
  target: { original: boolean; scope: string; animate: boolean },
  nowMs: number
): FlattenState {
  const to = target.original ? 1 : 0;
  if (!prev || prev.scope !== target.scope || !target.animate) {
    return { from: to, to, startMs: nowMs, scope: target.scope };
  }
  if (prev.to === to) return prev;
  return { from: flattenAt(prev, nowMs), to, startMs: nowMs, scope: target.scope };
}
