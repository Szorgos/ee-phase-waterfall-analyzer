import { useEffect, useLayoutEffect, useMemo, useState, type CSSProperties, type RefObject } from "react";
import {
  DRAWER_MAX_WIDTH,
  isDrawerLayout,
  nextLowHeightDrawer,
  useInspectorDockStore,
} from "@/store/inspectorDockStore";

export * from "@/store/inspectorDockStore";

/**
 * A keret hookja az inspektor helyéhez és méreteihez.
 * Mountoláskor szinkronizál a localStorage-ból, hogy tiszta indításkor (és izolált tesztekben)
 * mindig a tényleges mentett állapot érvényesüljön.
 */
export function useInspectorDock() {
  const dock = useInspectorDockStore((s) => s.dock);
  const userW = useInspectorDockStore((s) => s.userW);
  const userH = useInspectorDockStore((s) => s.userH);
  const setDock = useInspectorDockStore((s) => s.setDock);
  const setUserW = useInspectorDockStore((s) => s.setUserW);
  const setUserH = useInspectorDockStore((s) => s.setUserH);
  const resetAll = useInspectorDockStore((s) => s.resetAll);

  useLayoutEffect(() => {
    useInspectorDockStore.getState().reloadFromStorage();
  }, []);

  const style = useMemo<CSSProperties | undefined>(() => {
    if (userW === null && userH === null) return undefined;
    const vars: Record<string, string> = {};
    if (userW !== null) vars["--inspector-w-user"] = `${userW}px`;
    if (userH !== null) vars["--inspector-h-user"] = `${userH}px`;
    return vars as CSSProperties;
  }, [userW, userH]);

  return { dock, userW, userH, setDock, setUserW, setUserH, resetAll, style };
}

/**
 * Fiók-mód figyelése:
 * - szélesség < 1180 px (matchMedia);
 * - törzsterület (.e2-body) magassága < 560 px, hiszterézissel (576 px fölött lép ki).
 * A figyelt elem (.e2-body) magassága nem függ attól, hogy fiók-módban van-e az inspektor.
 */
export function useInspectorDrawerState(bodyRef: RefObject<HTMLElement | null>) {
  const [narrow, setNarrow] = useState<boolean>(() => isDrawerLayout());
  const [lowHeight, setLowHeight] = useState<boolean>(false);

  useEffect(() => {
    if (typeof window === "undefined" || typeof window.matchMedia !== "function") return;
    const mq = window.matchMedia(`(max-width: ${DRAWER_MAX_WIDTH}px)`);
    const update = () => setNarrow(mq.matches);
    update();
    if (typeof mq.addEventListener === "function") {
      mq.addEventListener("change", update);
      return () => mq.removeEventListener("change", update);
    }
    mq.addListener?.(update);
    return () => mq.removeListener?.(update);
  }, []);

  useEffect(() => {
    const el = bodyRef.current;
    if (!el) return;

    const applyHeight = (h: number) => {
      setLowHeight((prev) => nextLowHeightDrawer(prev, h));
    };

    const initialH = el.getBoundingClientRect().height;
    if (initialH > 0) applyHeight(initialH);

    if (typeof ResizeObserver === "undefined") return;
    const ro = new ResizeObserver((entries) => {
      const entry = entries[0];
      const h = entry ? entry.contentRect.height : el.getBoundingClientRect().height;
      applyHeight(h);
    });
    ro.observe(el);
    return () => ro.disconnect();
  }, [bodyRef]);

  return {
    isDrawer: narrow || lowHeight,
    narrow,
    lowHeight,
  };
}
