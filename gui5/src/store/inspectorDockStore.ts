import type { KeyboardEvent as ReactKeyboardEvent } from "react";
import { create } from "zustand";

/**
 * Az inspektor (Hangminőség-oszlop) közös elhelyezése, méretei és korlátai (V3 1b).
 * A `store/` alatt él, hogy a nézetek (pl. Beállítások › Általános) ne importáljanak a keretből (DESIGN.md 2.1).
 */

export type InspectorDock = "end" | "start" | "bottom";

export const INSPECTOR_DOCK_KEY = "aqulify_inspector_dock";
export const INSPECTOR_W_KEY = "aqulify_inspector_w";
export const INSPECTOR_H_KEY = "aqulify_inspector_h";

export const INSPECTOR_DOCK_DEFAULT: InspectorDock = "end";
export const INSPECTOR_W_DEFAULT = 340;
export const INSPECTOR_W_MIN = 300;
export const INSPECTOR_H_DEFAULT = 280;
export const INSPECTOR_H_MIN = 160;
export const STAGE_H_MIN = 240;

export const DRAWER_MAX_WIDTH = 1179;
export const DRAWER_BODY_H_ENTER = 560;
export const DRAWER_BODY_H_EXIT = 576;

export function isValidDock(v: unknown): v is InspectorDock {
  return v === "end" || v === "start" || v === "bottom";
}

export function readStoredDock(): InspectorDock {
  try {
    const raw = localStorage.getItem(INSPECTOR_DOCK_KEY);
    return isValidDock(raw) ? raw : INSPECTOR_DOCK_DEFAULT;
  } catch {
    return INSPECTOR_DOCK_DEFAULT;
  }
}

export function saveDock(dock: InspectorDock | null): void {
  try {
    if (dock === null) localStorage.removeItem(INSPECTOR_DOCK_KEY);
    else localStorage.setItem(INSPECTOR_DOCK_KEY, dock);
  } catch {
    /* a mentés hiánya esetén a következő indításkor alaphelyzet lesz */
  }
}

export function applyDockToDocument(dock: InspectorDock): void {
  if (typeof document !== "undefined") {
    document.documentElement.setAttribute("data-dock", dock);
  }
}

export function loadSavedWidth(): number | null {
  try {
    const raw = localStorage.getItem(INSPECTOR_W_KEY);
    if (raw === null) return null;
    const n = Number.parseInt(raw, 10);
    return Number.isFinite(n) && n >= INSPECTOR_W_MIN && n <= 4000 ? n : null;
  } catch {
    return null;
  }
}

export function saveWidth(w: number | null): void {
  try {
    if (w === null) localStorage.removeItem(INSPECTOR_W_KEY);
    else localStorage.setItem(INSPECTOR_W_KEY, String(w));
  } catch {
    /* a mentés hiánya csak annyit jelent, hogy a következő indításkor alapméret lesz */
  }
}

export function loadSavedHeight(): number | null {
  try {
    const raw = localStorage.getItem(INSPECTOR_H_KEY);
    if (raw === null) return null;
    const n = Number.parseInt(raw, 10);
    return Number.isFinite(n) && n >= INSPECTOR_H_MIN && n <= 4000 ? n : null;
  } catch {
    return null;
  }
}

export function saveHeight(h: number | null): void {
  try {
    if (h === null) localStorage.removeItem(INSPECTOR_H_KEY);
    else localStorage.setItem(INSPECTOR_H_KEY, String(h));
  } catch {
    /* a mentés hiánya esetén a következő indításkor alapmagasság lesz */
  }
}

export function isDrawerLayout(): boolean {
  return (
    typeof window !== "undefined" &&
    typeof window.matchMedia === "function" &&
    window.matchMedia(`(max-width: ${DRAWER_MAX_WIDTH}px)`).matches
  );
}

/**
 * Hiszterézises döntés a törzsterület magassága alapján:
 * 560 px alatt belép fiók-módba, 576 px fölött kilép belőle.
 * Nem pozitív (pl. nem elrendezett / jsdom) mérésnél a jelenlegi állapot marad.
 */
export function nextLowHeightDrawer(prevLow: boolean, bodyHeight: number): boolean {
  if (!Number.isFinite(bodyHeight) || bodyHeight <= 0) return prevLow;
  if (prevLow) return bodyHeight <= DRAWER_BODY_H_EXIT;
  return bodyHeight < DRAWER_BODY_H_ENTER;
}

/** A legnagyobb választható szélesség: széles ablakban az ablak fele, fiókként a 90%-a (a CSS ugyanígy vág). */
export function inspectorMaxWidth(drawer?: boolean): number {
  const vw = typeof window !== "undefined" ? window.innerWidth || 0 : 0;
  const inDrawer = drawer ?? isDrawerLayout();
  return Math.max(INSPECTOR_W_MIN, Math.floor(vw * (inDrawer ? 0.9 : 0.5)));
}

export function clampInspectorWidth(w: number, drawer?: boolean): number {
  return Math.round(Math.min(inspectorMaxWidth(drawer), Math.max(INSPECTOR_W_MIN, w)));
}

/**
 * A legnagyobb választható magasság alsó elhelyezésnél:
 * a törzsterület 50%-a, de a színpadnak legalább 240 px marad; a minimum minden esetben 160 px.
 */
export function inspectorMaxHeight(bodyHeight: number): number {
  const usable =
    Number.isFinite(bodyHeight) && bodyHeight > 0
      ? bodyHeight
      : typeof window !== "undefined" && window.innerHeight > 0
        ? window.innerHeight
        : 720;
  const half = Math.floor(usable * 0.5);
  const keepStage = Math.floor(usable - STAGE_H_MIN);
  return Math.max(INSPECTOR_H_MIN, Math.min(half, keepStage));
}

export function clampInspectorHeight(h: number, bodyHeight: number): number {
  return Math.round(Math.min(inspectorMaxHeight(bodyHeight), Math.max(INSPECTOR_H_MIN, h)));
}

export function isRtlDocument(): boolean {
  return typeof document !== "undefined" && document.documentElement.dir === "rtl";
}

/** Vizuális oldal ("left" | "right") átváltása logikai dokk-értékre ("start" | "end"), RTL-t figyelembe véve. */
export function visualSideToDock(side: "left" | "right", rtl: boolean = isRtlDocument()): "start" | "end" {
  if (rtl) return side === "right" ? "start" : "end";
  return side === "right" ? "end" : "start";
}

/** Logikai dokk-érték átváltása tényleges vizuális oldalra, RTL-t figyelembe véve. */
export function dockToVisualSide(dock: InspectorDock, rtl: boolean = isRtlDocument()): "left" | "right" | "bottom" {
  if (dock === "bottom") return "bottom";
  if (rtl) return dock === "end" ? "left" : "right";
  return dock === "end" ? "right" : "left";
}

function isEditableElement(el: EventTarget | null): boolean {
  if (!el || !(el instanceof HTMLElement)) return false;
  const tag = el.tagName.toLowerCase();
  return tag === "input" || tag === "textarea" || tag === "select" || el.isContentEditable;
}

/**
 * Alt+Shift+← / → / ↓ billentyűparancs kiértékelése.
 * Szövegmezőben (input/textarea/select/contenteditable) nem hat, mert macOS-en ott szókijelölés.
 */
export function dockFromAltShiftKey(
  e: KeyboardEvent | ReactKeyboardEvent,
  rtl: boolean = isRtlDocument()
): InspectorDock | null {
  if (!e.altKey || !e.shiftKey || e.ctrlKey || e.metaKey) return null;
  if (isEditableElement(e.target)) return null;
  if (e.key === "ArrowLeft") return visualSideToDock("left", rtl);
  if (e.key === "ArrowRight") return visualSideToDock("right", rtl);
  if (e.key === "ArrowDown") return "bottom";
  return null;
}

export interface InspectorPagePanel {
  open: boolean;
  toggle: () => void;
}

export interface InspectorDockStoreState {
  dock: InspectorDock;
  userW: number | null;
  userH: number | null;
  /** Fiók-mód (< 1180 px szélesség vagy < 560 px törzsmagasság); a keret szinkronizálja. */
  isDrawer: boolean;
  /**
   * A nézet kérheti, hogy széles ablakban (dokkolt panelnél) az oldalsó panel becsukható legyen: ilyenkor a felső sáv
   * panelgombja széles ablakban is látszik, és ezt az állapotot váltja. `null` (alap): a panel mindig látszik.
   * Fiók-módban nem hat: ott a panel nyitását továbbra is a keret saját állapota adja.
   */
  pagePanel: InspectorPagePanel | null;
  setPagePanel: (panel: InspectorPagePanel | null) => void;
  /** A keret jelzi: a dokkolt panel most ténylegesen rejtve van (keret nélkül, fiók-módban és más nézetben hamis). */
  panelHidden: boolean;
  setPanelHidden: (hidden: boolean) => void;
  setDock: (dock: InspectorDock, persist?: boolean) => void;
  setUserW: (w: number | null, persist: boolean) => void;
  setUserH: (h: number | null, persist: boolean) => void;
  setIsDrawer: (drawer: boolean) => void;
  resetAll: () => void;
  reloadFromStorage: () => void;
}

const initialDock = readStoredDock();
applyDockToDocument(initialDock);

export const useInspectorDockStore = create<InspectorDockStoreState>((set) => ({
  dock: initialDock,
  userW: loadSavedWidth(),
  userH: loadSavedHeight(),
  isDrawer: isDrawerLayout(),
  pagePanel: null,

  setPagePanel: (pagePanel) => set({ pagePanel }),
  panelHidden: false,
  setPanelHidden: (panelHidden) => set((prev) => (prev.panelHidden === panelHidden ? prev : { panelHidden })),

  setDock: (dock, persist = true) => {
    const valid = isValidDock(dock) ? dock : INSPECTOR_DOCK_DEFAULT;
    applyDockToDocument(valid);
    if (persist) saveDock(valid);
    set({ dock: valid });
  },

  setUserW: (w, persist) => {
    set({ userW: w });
    if (persist) saveWidth(w);
  },

  setUserH: (h, persist) => {
    set({ userH: h });
    if (persist) saveHeight(h);
  },

  setIsDrawer: (drawer) => {
    set((prev) => (prev.isDrawer === drawer ? prev : { isDrawer: drawer }));
  },

  resetAll: () => {
    saveDock(null);
    saveWidth(null);
    saveHeight(null);
    applyDockToDocument(INSPECTOR_DOCK_DEFAULT);
    set({ dock: INSPECTOR_DOCK_DEFAULT, userW: null, userH: null });
  },

  reloadFromStorage: () => {
    const dock = readStoredDock();
    applyDockToDocument(dock);
    set({
      dock,
      userW: loadSavedWidth(),
      userH: loadSavedHeight(),
      isDrawer: isDrawerLayout(),
    });
  },
}));
