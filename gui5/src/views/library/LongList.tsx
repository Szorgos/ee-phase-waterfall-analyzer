import {
  useCallback,
  useEffect,
  useLayoutEffect,
  useRef,
  useState,
  type CSSProperties,
  type FocusEvent,
  type KeyboardEvent,
  type MouseEvent,
  type ReactNode,
} from "react";
import { flushSync } from "react-dom";

/** Ennyi sorig minden sor felépül; fölötte csak a láthatók (és a ráhagyás). */
export const WINDOW_LIMIT = 200;
/** Ráhagyás sorokban a látható rész fölött és alatt: gyors görgetéskor és Tab-léptetéskor is van kész sor. */
const OVERSCAN = 8;
/** Nagy ugráskor (egyetlen eddigi sor sem látszik) ennyi; a teljes ráhagyás a görgetés megállása után épül fel. */
const OVERSCAN_JUMP = 2;
const SETTLE_MS = 120;
/** A sorok közti rés (ugyanannyi, mint a rövid listák CSS-ében a `gap`). */
const ROW_GAP = 1;

/** A többitől eltérő magasságú sor (a Sorban a szóló szám): a magassága és a fölötte-alatta álló margó. */
export interface TallRow {
  index: number;
  height: number;
  margin: number;
}

/** A sorok helye számítással: minden sor azonos magas, legfeljebb egy (`tall`) tér el. */
export function rowLayout(count: number, rowHeight: number, tall?: TallRow | null) {
  const pitch = rowHeight + ROW_GAP;
  const t = tall && tall.index >= 0 && tall.index < count ? tall : null;
  const extra = t ? t.height + 2 * t.margin - rowHeight : 0;
  const top = (i: number) => i * pitch + (t && i > t.index ? extra : 0) + (t && i === t.index ? t.margin : 0);
  return {
    top,
    height: (i: number) => (t && i === t.index ? t.height : rowHeight),
    total: count > 0 ? count * pitch - ROW_GAP + extra : 0,
    /** Melyik sor áll az `y` magasságban (a listán kívül a szélső sor). */
    at: (y: number) => {
      let i: number;
      if (!t || y < t.index * pitch) i = Math.floor(y / pitch);
      else if (y < (t.index + 1) * pitch + extra) i = t.index;
      else i = Math.floor((y - extra) / pitch);
      return Math.max(0, Math.min(count - 1, i));
    },
  };
}

/** Egy sor helye a listában; a sor komponense a `rowAttrs`-szal teszi ki a gyökérelemére. */
export interface RowSlot {
  index: number;
  size: number;
  /** Csak ablakozott listában: számított hely és magasság (px) */
  top?: number;
  height?: number;
  /** Az összes sor áll (keresés az oldalon): a nem látható sorok rajza halasztható, a magasságuk rögzített */
  deferred?: boolean;
}

export function rowAttrs({ index, size, top, height, deferred }: RowSlot) {
  const style: CSSProperties | undefined =
    top === undefined
      ? undefined
      : {
          position: "absolute",
          left: 0,
          right: 0,
          top,
          height,
          margin: 0,
          contentVisibility: deferred ? "auto" : undefined,
        };
  // A képernyőolvasó ebből tudja a sor számát és a lista hosszát akkor is, ha nem minden sor van felépítve
  return { role: "listitem", "aria-posinset": index + 1, "aria-setsize": size, "data-sor": index, style };
}

/** A sor művelete a gombján (`data-muv`): ebből tudja a lista, hová kerüljön a fókusz a művelet után. */
export type RowAction = "up" | "down" | "remove";

/** A lista látható részét határoló ősök (görgetők és levágó dobozok). */
function clippingAncestors(el: HTMLElement): HTMLElement[] {
  const out: HTMLElement[] = [];
  for (let p = el.parentElement; p && p !== document.documentElement; p = p.parentElement) {
    if (p !== document.body && /auto|scroll|hidden|clip/.test(getComputedStyle(p).overflowY)) out.push(p);
  }
  return out;
}

/**
 * Hosszú számlista (Sor, megnyitott lista, mappa számai). `WINDOW_LIMIT` sorig minden sor felépül, a CSS szerinti
 * elrendezésben; fölötte csak a látható sorok és egy kis ráhagyás, számított helyen, így a görgetősáv, a szóló számra
 * görgetés és a sorok helye pontos.
 *
 * - A szóló sor (`current`) és a fókuszban lévő sor a két szomszédjával mindig fel van építve: a `scrollIntoView` a
 *   valódi helyre visz, és a Tab onnan lép tovább, ahol a fókusz áll, akkor is, ha közben elgörgettek onnan.
 * - Billentyűvel indított Feljebb / Lejjebb után a fókusz a számmal megy, törlés után a helyére lépő sorra kerül.
 * - Ctrl+F-re (oldalon belüli keresés) minden sor felépül, mert a megjelenítő csak a meglévő szövegben keres.
 */
export function LongList<T>({
  className,
  items,
  rowHeight,
  tall,
  current = -1,
  onRowKey,
  children,
}: {
  className: string;
  items: readonly T[];
  rowHeight: number;
  tall?: TallRow | null;
  current?: number;
  /** Alt + fel / le és Delete egy soron; igazat ad, ha a műveletet elküldte (a fókusz akkor az elemmel megy) */
  onRowKey?: (index: number, action: RowAction) => boolean;
  children: (item: T, slot: RowSlot) => ReactNode;
}) {
  const count = items.length;
  const windowed = count > WINDOW_LIMIT;
  const layout = rowLayout(count, rowHeight, tall);
  const layoutRef = useRef(layout);
  layoutRef.current = layout;

  const listRef = useRef<HTMLDivElement | null>(null);
  const innerRef = useRef<HTMLDivElement | null>(null);
  const clipRef = useRef<HTMLElement[]>([]);
  const focusRef = useRef(-1);
  const [range, setRange] = useState<readonly [number, number]>([0, 40]);
  const [all, setAll] = useState(false);

  const rangeRef = useRef(range);
  const settleRef = useRef(0);

  const measure = useCallback((settled = false) => {
    const el = innerRef.current;
    if (!el) return;
    let from = 0;
    let to = window.innerHeight;
    for (const c of clipRef.current) {
      const r = c.getBoundingClientRect();
      from = Math.max(from, r.top);
      to = Math.min(to, r.bottom);
    }
    if (to <= from) return;
    const y = el.getBoundingClientRect().top;
    const a = layoutRef.current.at(from - y);
    const b = layoutRef.current.at(to - y) + 1;
    const p = rangeRef.current;
    const jump = !settled && (a >= p[1] || b <= p[0]);
    window.clearTimeout(settleRef.current);
    if (jump) settleRef.current = window.setTimeout(() => measure(true), SETTLE_MS);
    // Egyébként négyes lépcsőkben: kis görgetésnél nem változik a felépített rész
    const first = jump ? Math.max(0, a - OVERSCAN_JUMP) : Math.floor(Math.max(0, a - OVERSCAN) / 4) * 4;
    const last = jump ? b + OVERSCAN_JUMP : Math.ceil((b + OVERSCAN) / 4) * 4;
    if (p[0] === first && p[1] === last) return;
    rangeRef.current = [first, last];
    setRange(rangeRef.current);
  }, []);

  useLayoutEffect(() => {
    if (!windowed || !innerRef.current) return;
    clipRef.current = clippingAncestors(innerRef.current);
    // Azonnal rajzol: a görgetés képkockájában már az új sorok látszanak
    const now = () => flushSync(() => measure());
    const onScroll = (e: Event) => {
      if (e.target instanceof Node && innerRef.current && e.target.contains(innerRef.current)) now();
    };
    document.addEventListener("scroll", onScroll, { capture: true, passive: true });
    window.addEventListener("resize", now);
    const ro = typeof ResizeObserver === "undefined" ? null : new ResizeObserver(() => measure());
    for (const c of clipRef.current) ro?.observe(c);
    return () => {
      document.removeEventListener("scroll", onScroll, { capture: true });
      window.removeEventListener("resize", now);
      ro?.disconnect();
      window.clearTimeout(settleRef.current);
    };
  }, [windowed, measure]);

  useLayoutEffect(() => {
    if (windowed) measure();
  }, [windowed, measure, count, rowHeight, tall?.index]);

  useEffect(() => {
    if (!windowed) return;
    const onKey = (e: globalThis.KeyboardEvent) => {
      if (((e.ctrlKey || e.metaKey) && !e.altKey && e.key.toLowerCase() === "f") || e.key === "F3") {
        flushSync(() => setAll(true));
      }
    };
    window.addEventListener("keydown", onKey, true);
    return () => window.removeEventListener("keydown", onKey, true);
  }, [windowed]);

  const rowOf = (target: EventTarget) => {
    const row = (target as Element).closest?.("[data-sor]");
    return row && listRef.current?.contains(row) ? Number(row.getAttribute("data-sor")) : -1;
  };
  const onFocus = (e: FocusEvent) => {
    const i = rowOf(e.target);
    if (i >= 0) focusRef.current = i;
  };

  // A művelet után a lista a motortól jön vissza, és a sorok újraépülnek: a fókuszt akkor kell visszatenni
  const pending = useRef<{ index: number; action: RowAction; at: number } | null>(null);
  const onClick = (e: MouseEvent) => {
    if (e.detail !== 0) return; // egérrel a mutató marad a helyén
    const action = (e.target as Element).closest?.("[data-muv]")?.getAttribute("data-muv") as RowAction | undefined;
    const i = rowOf(e.target);
    if (!action || i < 0) return;
    pending.current = { index: action === "up" ? i - 1 : action === "down" ? i + 1 : i, action, at: Date.now() };
  };
  const onKeyDown = (e: KeyboardEvent<HTMLElement>) => {
    if (!onRowKey || e.ctrlKey || e.metaKey || e.shiftKey || (e.target as Element).closest('[role="menu"], input')) return;
    const action: RowAction | null = e.altKey ? (e.key === "ArrowUp" ? "up" : e.key === "ArrowDown" ? "down" : null) : e.key === "Delete" ? "remove" : null;
    const i = rowOf(e.target);
    if (!action || i < 0) return;
    e.preventDefault();
    if (onRowKey(i, action)) pending.current = { index: action === "up" ? i - 1 : action === "down" ? i + 1 : i, action, at: Date.now() };
  };
  useLayoutEffect(() => {
    const p = pending.current;
    pending.current = null;
    const list = listRef.current;
    if (!p || !list || Date.now() - p.at > 2000) return;
    const active = document.activeElement;
    if (active && active !== document.body && !list.contains(active)) return;
    const row = list.querySelector(`[data-sor="${Math.min(p.index, items.length - 1)}"]`);
    const target =
      row?.querySelector<HTMLElement>(`[data-muv="${p.action}"]:not(:disabled)`) ??
      row?.querySelector<HTMLElement>("[data-muv]:not(:disabled)") ??
      row?.querySelector<HTMLElement>(".aq-zt-szam-fo");
    target?.focus();
  }, [items]);

  const slot = (i: number): RowSlot =>
    windowed
      ? { index: i, size: count, top: layout.top(i), height: layout.height(i), deferred: all || undefined }
      : { index: i, size: count };

  let rows: number[];
  if (!windowed || all) rows = items.map((_, i) => i);
  else {
    const first = Math.min(range[0], Math.max(0, count - 1));
    const last = Math.min(range[1], count);
    const f = focusRef.current;
    const keep = [current, ...(f >= 0 ? [f - 1, f, f + 1] : [])].filter((i) => i >= 0 && i < count);
    const set = new Set(keep);
    for (let i = first; i < last; i++) set.add(i);
    rows = [...set].sort((a, b) => a - b);
  }
  const body = rows.map((i) => children(items[i]!, slot(i)));

  return (
    <div ref={listRef} className={className} role="list" onFocus={onFocus} onClick={onClick} onKeyDown={onKeyDown}>
      {windowed ? (
        <div ref={innerRef} style={{ position: "relative", flex: "none", height: layout.total, overflowAnchor: "none" }}>
          {body}
        </div>
      ) : (
        body
      )}
    </div>
  );
}
