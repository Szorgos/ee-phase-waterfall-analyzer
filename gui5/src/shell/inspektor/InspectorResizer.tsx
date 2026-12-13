import {
  useEffect,
  useRef,
  useState,
  type KeyboardEvent as ReactKeyboardEvent,
  type PointerEvent as ReactPointerEvent,
  type RefObject,
} from "react";
import {
  INSPECTOR_H_DEFAULT,
  INSPECTOR_H_MIN,
  INSPECTOR_W_DEFAULT,
  INSPECTOR_W_KEY,
  INSPECTOR_W_MIN,
  clampInspectorHeight,
  clampInspectorWidth,
  dockFromAltShiftKey,
  inspectorMaxHeight,
  inspectorMaxWidth,
  isRtlDocument,
  useInspectorDock,
  type InspectorDock,
} from "./useInspectorDock";

/**
 * Az inspektor egérrel és billentyűzettel állítható méretezője mindhárom helyen (5.1.1 + V3 1b).
 * - Oldalt (jobbra vagy balra): szélesség (`aqulify_inspector_w`), 300 px – 50% (fiók: 90%), alap 340 px.
 *   A fogantyú mindig a színpad felőli élen van; balra helyezve (vagy RTL-ben jobbra) az irány megfordul.
 * - Alul: magasság (`aqulify_inspector_h`), 160 px – törzsterület 50%-a (színpad ≥ 240 px), alap 280 px.
 *   Vízszintes elválasztó (`aria-orientation="horizontal"`), ↑/↓ 16 px, Shift 64 px, Home/End, Enter/dupla kattintás.
 * - Alt+Shift+← / → / ↓ a fogantyún közvetlenül áthelyez.
 */

export { INSPECTOR_W_KEY, INSPECTOR_W_DEFAULT, INSPECTOR_W_MIN, inspectorMaxWidth, clampInspectorWidth };

const STEP = 16;
const STEP_BIG = 64;

/** Visszafelé kompatibilis wrapper a korábbi hívóknak. */
export function useInspectorWidth() {
  const { userW, style, setUserW } = useInspectorDock();
  return { userW, style, set: setUserW };
}

export function InspectorResizer({
  label,
  horizontalLabel,
  dock = "end",
  isDrawer = false,
  userW,
  userH = null,
  onChange,
  onChangeHeight,
  onAltShiftDock,
  asideRef,
  bodyRef,
  open,
}: {
  label: string;
  horizontalLabel?: string;
  dock?: InspectorDock;
  isDrawer?: boolean;
  userW: number | null;
  userH?: number | null;
  /** persist=false húzás közben (csak megjelenítés), true elengedéskor és billentyűnél */
  onChange: (w: number | null, persist: boolean) => void;
  onChangeHeight?: (h: number | null, persist: boolean) => void;
  onAltShiftDock?: (next: InspectorDock) => void;
  asideRef: RefObject<HTMLElement | null>;
  bodyRef?: RefObject<HTMLElement | null>;
  /** fiókként (keskeny / alacsony ablak) a fogantyú csak nyitott fióknál látszik */
  open: boolean;
}) {
  const dragging = useRef(false);
  const dragAxis = useRef<"x" | "y">("x");
  const frame = useRef<number | null>(null);
  const lastVal = useRef<number | null>(null);
  const [active, setActive] = useState(false);

  const horizontal = !isDrawer && dock === "bottom";

  const isVisualLeft = (): boolean => {
    const rtl = isRtlDocument();
    if (isDrawer) return rtl;
    return dock === "start" ? !rtl : rtl;
  };

  const getBodyRect = (): DOMRect | null =>
    bodyRef?.current?.getBoundingClientRect() ?? asideRef.current?.parentElement?.getBoundingClientRect() ?? null;

  const currentWidth = (): number => {
    const measured = asideRef.current?.getBoundingClientRect().width ?? 0;
    return measured > 0 ? Math.round(measured) : (userW ?? INSPECTOR_W_DEFAULT);
  };

  const currentHeight = (): number => {
    const measured = asideRef.current?.getBoundingClientRect().height ?? 0;
    return measured > 0 ? Math.round(measured) : (userH ?? INSPECTOR_H_DEFAULT);
  };

  const widthFromPointer = (clientX: number): number => {
    const onLeft = isVisualLeft();
    const body = getBodyRect();
    const right = body && body.width > 0 ? body.right : window.innerWidth;
    const left = body && body.width > 0 ? body.left : 0;
    const aside = asideRef.current;
    const cs = aside ? window.getComputedStyle(aside) : null;
    const gap = cs ? Number.parseFloat(onLeft ? cs.marginLeft : cs.marginRight) || 0 : 0;
    return clampInspectorWidth((onLeft ? clientX - left : right - clientX) - gap, isDrawer);
  };

  const heightFromPointer = (clientY: number): number => {
    const body = getBodyRect();
    const bodyH = body && body.height > 0 ? body.height : window.innerHeight;
    const bottom = body && body.height > 0 ? body.bottom : window.innerHeight;
    const aside = asideRef.current;
    const cs = aside ? window.getComputedStyle(aside) : null;
    const gap = cs ? Number.parseFloat(cs.marginBottom) || 0 : 0;
    return clampInspectorHeight(bottom - clientY - gap, bodyH);
  };

  useEffect(
    () => () => {
      if (frame.current !== null) cancelAnimationFrame(frame.current);
      document.documentElement.classList.remove("e2-resizing", "e2-resizing-x", "e2-resizing-y");
    },
    []
  );

  const onPointerDown = (e: ReactPointerEvent<HTMLDivElement>) => {
    if (e.button !== 0) return;
    e.preventDefault();
    dragging.current = true;
    dragAxis.current = horizontal ? "y" : "x";
    setActive(true);
    e.currentTarget.setPointerCapture?.(e.pointerId);
    document.documentElement.classList.add(
      "e2-resizing",
      horizontal ? "e2-resizing-y" : "e2-resizing-x"
    );
  };

  const onPointerMove = (e: ReactPointerEvent<HTMLDivElement>) => {
    if (!dragging.current) return;
    const axis = dragAxis.current;
    lastVal.current = axis === "y" ? heightFromPointer(e.clientY) : widthFromPointer(e.clientX);
    // legfeljebb képkockánként egy átméretezés (a vásznak ResizeObserverrel követik)
    if (frame.current === null) {
      frame.current = requestAnimationFrame(() => {
        frame.current = null;
        if (lastVal.current === null) return;
        if (axis === "y") onChangeHeight?.(lastVal.current, false);
        else onChange(lastVal.current, false);
      });
    }
  };

  const endDrag = (e: ReactPointerEvent<HTMLDivElement>) => {
    if (!dragging.current) return;
    const axis = dragAxis.current;
    dragging.current = false;
    setActive(false);
    e.currentTarget.releasePointerCapture?.(e.pointerId);
    document.documentElement.classList.remove("e2-resizing", "e2-resizing-x", "e2-resizing-y");
    if (frame.current !== null) {
      cancelAnimationFrame(frame.current);
      frame.current = null;
    }
    if (lastVal.current !== null) {
      if (axis === "y") onChangeHeight?.(lastVal.current, true);
      else onChange(lastVal.current, true);
    }
    lastVal.current = null;
  };

  const onKeyDown = (e: ReactKeyboardEvent<HTMLDivElement>) => {
    // Alt+Shift+nyíl közvetlenül áthelyez, ha a fókusz a méretező fogantyún van
    const altShiftNext = dockFromAltShiftKey(e);
    if (altShiftNext && onAltShiftDock) {
      e.preventDefault();
      e.stopPropagation();
      onAltShiftDock(altShiftNext);
      return;
    }

    const step = e.shiftKey ? STEP_BIG : STEP;

    if (horizontal) {
      const bodyH = getBodyRect()?.height ?? 0;
      const cur = currentHeight();
      let next: number | null | undefined;
      if (e.key === "ArrowUp") next = cur + step;
      else if (e.key === "ArrowDown") next = cur - step;
      else if (e.key === "Home") next = INSPECTOR_H_MIN;
      else if (e.key === "End") next = inspectorMaxHeight(bodyH);
      else if (e.key === "Enter") next = null;
      if (next === undefined) return;
      e.preventDefault();
      onChangeHeight?.(next === null ? null : clampInspectorHeight(next, bodyH), true);
      return;
    }

    const onLeft = isVisualLeft();
    const cur = currentWidth();
    let next: number | null | undefined;
    // A fogantyú mindig a színpad felőli élen van: jobb oldali sávnál balra növel, bal oldali sávnál jobbra növel
    if (e.key === "ArrowLeft") next = cur + (onLeft ? -step : step);
    else if (e.key === "ArrowRight") next = cur + (onLeft ? step : -step);
    else if (e.key === "Home") next = INSPECTOR_W_MIN;
    else if (e.key === "End") next = inspectorMaxWidth(isDrawer);
    else if (e.key === "Enter") next = null;
    if (next === undefined) return;
    e.preventDefault();
    onChange(next === null ? null : clampInspectorWidth(next, isDrawer), true);
  };

  const bodyH = getBodyRect()?.height ?? 0;
  const ariaLabel = horizontal ? (horizontalLabel ?? label) : label;
  const valueMin = horizontal ? INSPECTOR_H_MIN : INSPECTOR_W_MIN;
  const valueMax = horizontal ? inspectorMaxHeight(bodyH) : inspectorMaxWidth(isDrawer);
  const valueNow = horizontal ? (userH ?? INSPECTOR_H_DEFAULT) : (userW ?? INSPECTOR_W_DEFAULT);

  return (
    <div
      role="separator"
      aria-orientation={horizontal ? "horizontal" : "vertical"}
      aria-label={ariaLabel}
      aria-controls="e2-inspector-pane"
      aria-valuemin={valueMin}
      aria-valuemax={valueMax}
      aria-valuenow={valueNow}
      aria-valuetext={`${valueNow} px`}
      title={ariaLabel}
      tabIndex={0}
      className={horizontal ? "e2-insp-resizer e2-insp-resizer-h" : "e2-insp-resizer"}
      data-orientation={horizontal ? "horizontal" : "vertical"}
      data-edge={horizontal ? "bottom" : isDrawer ? "end" : dock}
      data-active={active ? "true" : undefined}
      data-open={open ? "true" : "false"}
      data-testid="inspector-resizer"
      onPointerDown={onPointerDown}
      onPointerMove={onPointerMove}
      onPointerUp={endDrag}
      onPointerCancel={endDrag}
      onDoubleClick={() => (horizontal ? onChangeHeight?.(null, true) : onChange(null, true))}
      onKeyDown={onKeyDown}
    />
  );
}
