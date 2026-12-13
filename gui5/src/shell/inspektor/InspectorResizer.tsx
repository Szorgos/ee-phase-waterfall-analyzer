import {
  useCallback,
  useEffect,
  useRef,
  useState,
  type CSSProperties,
  type KeyboardEvent as ReactKeyboardEvent,
  type PointerEvent as ReactPointerEvent,
  type RefObject,
} from "react";

/**
 * Az inspektor (jobb oldali sáv) egérrel és billentyűzettel állítható szélessége (5.1.1).
 * - A felhasználó által választott szélesség a `--inspector-w-user` változóba kerül, és mentve marad.
 * - A tényleges szélességet a CSS korlátozza (shell.css): széles ablakban az ablak feléig, fiókként 90%-ig,
 *   így az ablak átméretezésekor sem lóg ki.
 * - Dupla kattintás (vagy Enter a fogantyún): vissza az alapméretre (a mentett érték törlődik).
 */

export const INSPECTOR_W_KEY = "aqulify_inspector_w";
export const INSPECTOR_W_DEFAULT = 340;
export const INSPECTOR_W_MIN = 300;
const STEP = 16;
const STEP_BIG = 64;

function isDrawerLayout(): boolean {
  return typeof window.matchMedia === "function" && window.matchMedia("(max-width: 1179px)").matches;
}

/** A legnagyobb választható szélesség: széles ablakban az ablak fele, fiókként a 90%-a (a CSS ugyanígy vág). */
export function inspectorMaxWidth(): number {
  const vw = window.innerWidth || 0;
  return Math.max(INSPECTOR_W_MIN, Math.floor(vw * (isDrawerLayout() ? 0.9 : 0.5)));
}

export function clampInspectorWidth(w: number): number {
  return Math.round(Math.min(inspectorMaxWidth(), Math.max(INSPECTOR_W_MIN, w)));
}

function loadSavedWidth(): number | null {
  try {
    const raw = localStorage.getItem(INSPECTOR_W_KEY);
    if (raw === null) return null;
    const n = Number.parseInt(raw, 10);
    return Number.isFinite(n) && n >= INSPECTOR_W_MIN && n <= 4000 ? n : null;
  } catch {
    return null;
  }
}

function saveWidth(w: number | null): void {
  try {
    if (w === null) localStorage.removeItem(INSPECTOR_W_KEY);
    else localStorage.setItem(INSPECTOR_W_KEY, String(w));
  } catch {
    /* a mentés hiánya csak annyit jelent, hogy a következő indításkor alapméret lesz */
  }
}

/** A keret gyökerére teendő stílus (a felhasználó választott szélessége), és az állítás függvényei. */
export function useInspectorWidth() {
  const [userW, setUserW] = useState<number | null>(() => loadSavedWidth());
  const style: CSSProperties | undefined =
    userW === null ? undefined : ({ "--inspector-w-user": `${userW}px` } as CSSProperties);
  const set = useCallback((w: number | null, persist: boolean) => {
    setUserW(w);
    if (persist) saveWidth(w);
  }, []);
  return { userW, style, set };
}

export function InspectorResizer({
  label,
  userW,
  onChange,
  asideRef,
  open,
}: {
  label: string;
  userW: number | null;
  /** persist=false húzás közben (csak megjelenítés), true elengedéskor és billentyűnél */
  onChange: (w: number | null, persist: boolean) => void;
  asideRef: RefObject<HTMLElement | null>;
  /** fiókként (keskeny ablak) a fogantyú csak nyitott fióknál látszik */
  open: boolean;
}) {
  const dragging = useRef(false);
  const frame = useRef<number | null>(null);
  const lastW = useRef<number | null>(null);
  const [active, setActive] = useState(false);

  const currentWidth = (): number => {
    const measured = asideRef.current?.getBoundingClientRect().width ?? 0;
    return measured > 0 ? Math.round(measured) : (userW ?? INSPECTOR_W_DEFAULT);
  };

  const widthFromPointer = (clientX: number): number => {
    const rtl = document.documentElement.dir === "rtl";
    const body = asideRef.current?.parentElement?.getBoundingClientRect();
    const right = body ? body.right : window.innerWidth;
    const left = body ? body.left : 0;
    // 2.0: az inspektor kártya, a záró élén margóval; a szélesség a kártyáé, a margó nélkül
    const aside = asideRef.current;
    const cs = aside ? window.getComputedStyle(aside) : null;
    const gap = cs ? Number.parseFloat(rtl ? cs.marginLeft : cs.marginRight) || 0 : 0;
    return clampInspectorWidth((rtl ? clientX - left : right - clientX) - gap);
  };

  useEffect(
    () => () => {
      if (frame.current !== null) cancelAnimationFrame(frame.current);
      document.documentElement.classList.remove("e2-resizing");
    },
    []
  );

  const onPointerDown = (e: ReactPointerEvent<HTMLDivElement>) => {
    if (e.button !== 0) return;
    e.preventDefault();
    dragging.current = true;
    setActive(true);
    e.currentTarget.setPointerCapture?.(e.pointerId);
    document.documentElement.classList.add("e2-resizing");
  };

  const onPointerMove = (e: ReactPointerEvent<HTMLDivElement>) => {
    if (!dragging.current) return;
    lastW.current = widthFromPointer(e.clientX);
    // legfeljebb képkockánként egy átméretezés (a vásznak ResizeObserverrel követik)
    if (frame.current === null) {
      frame.current = requestAnimationFrame(() => {
        frame.current = null;
        if (lastW.current !== null) onChange(lastW.current, false);
      });
    }
  };

  const endDrag = (e: ReactPointerEvent<HTMLDivElement>) => {
    if (!dragging.current) return;
    dragging.current = false;
    setActive(false);
    e.currentTarget.releasePointerCapture?.(e.pointerId);
    document.documentElement.classList.remove("e2-resizing");
    if (frame.current !== null) {
      cancelAnimationFrame(frame.current);
      frame.current = null;
    }
    if (lastW.current !== null) onChange(lastW.current, true);
    lastW.current = null;
  };

  const onKeyDown = (e: ReactKeyboardEvent<HTMLDivElement>) => {
    const rtl = document.documentElement.dir === "rtl";
    const step = e.shiftKey ? STEP_BIG : STEP;
    const cur = currentWidth();
    let next: number | null | undefined;
    // A fogantyú a sáv kezdő élén van: balra mozgatva (LTR) a sáv szélesedik
    if (e.key === "ArrowLeft") next = cur + (rtl ? -step : step);
    else if (e.key === "ArrowRight") next = cur + (rtl ? step : -step);
    else if (e.key === "Home") next = INSPECTOR_W_MIN;
    else if (e.key === "End") next = inspectorMaxWidth();
    else if (e.key === "Enter") next = null;
    if (next === undefined) return;
    e.preventDefault();
    onChange(next === null ? null : clampInspectorWidth(next), true);
  };

  const now = userW ?? INSPECTOR_W_DEFAULT;
  return (
    <div
      role="separator"
      aria-orientation="vertical"
      aria-label={label}
      aria-controls="e2-inspector-pane"
      aria-valuemin={INSPECTOR_W_MIN}
      aria-valuemax={inspectorMaxWidth()}
      aria-valuenow={now}
      aria-valuetext={`${now} px`}
      title={label}
      tabIndex={0}
      className="e2-insp-resizer"
      data-active={active ? "true" : undefined}
      data-open={open ? "true" : "false"}
      data-testid="inspector-resizer"
      onPointerDown={onPointerDown}
      onPointerMove={onPointerMove}
      onPointerUp={endDrag}
      onPointerCancel={endDrag}
      onDoubleClick={() => onChange(null, true)}
      onKeyDown={onKeyDown}
    />
  );
}
