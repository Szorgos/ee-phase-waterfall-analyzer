/**
 * Nagyobb analóg gépek és teljes képernyős mód tesztjei (2026-12-25):
 * - belépés és kilépés minden módon (gomb, F11, dupla kattintás, Esc, fullscreenchange, aether-fullscreen-exit);
 * - elhalványulás időzítője (hamis órával): 3 s után elhalványul, mozdításra visszajön, szünetben és fókuszban nem tűnik el;
 * - fókuszcsapda, Szóköz lejátszás/szünet, kilépéskor fókusz visszatérése a belépő gombra;
 * - a rendes nézet animációs hurka teljes képernyő közben áll (egyszerre egy hurok fut);
 * - a natív híd (`setWindowFullscreen`) három ága (aetherWindowFullscreen, szabványos Fullscreen API, tartalék);
 * - a rajztól való eltérések (nincs sarokfelirat normál lejátszáskor, nincs backdrop-filter a vezérlősávon, „?” súgó).
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { AnalogStage } from "@/views/sound/AnalogStage";
import { FULLSCREEN_IDLE_MS } from "@/views/sound/analog/AnalogFullscreen";
import { setWindowFullscreen } from "@/ws/nativeBridge";
import type { ClientMessage, SpectrumMessage } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const GUI5 = process.cwd();

describe("setWindowFullscreen natív híd (három ág)", () => {
  const origAether = window.aetherWindowFullscreen;
  const origReq = document.documentElement.requestFullscreen;
  const origExit = document.exitFullscreen;
  const origFsEl = Object.getOwnPropertyDescriptor(document, "fullscreenElement");

  afterEach(() => {
    window.aetherWindowFullscreen = origAether;
    Object.defineProperty(document.documentElement, "requestFullscreen", {
      configurable: true,
      writable: true,
      value: origReq,
    });
    Object.defineProperty(document, "exitFullscreen", {
      configurable: true,
      writable: true,
      value: origExit,
    });
    if (origFsEl) Object.defineProperty(document, "fullscreenElement", origFsEl);
    else delete (document as unknown as Record<string, unknown>).fullscreenElement;
    vi.restoreAllMocks();
  });

  it("1. ág: ha van window.aetherWindowFullscreen, azt hívja és true-t ad", () => {
    const spy = vi.fn();
    window.aetherWindowFullscreen = spy;
    expect(setWindowFullscreen(true)).toBe(true);
    expect(setWindowFullscreen(false)).toBe(true);
    expect(spy).toHaveBeenNthCalledWith(1, true);
    expect(spy).toHaveBeenNthCalledWith(2, false);
  });

  it("2. ág: natív híd nélkül a szabványos Fullscreen API-t hívja, a hibát csendben elnyeli", () => {
    window.aetherWindowFullscreen = undefined;
    const req = vi.fn(() => Promise.reject(new Error("denied")));
    const exit = vi.fn(() => Promise.reject(new Error("not active")));
    Object.defineProperty(document.documentElement, "requestFullscreen", {
      configurable: true,
      writable: true,
      value: req,
    });
    Object.defineProperty(document, "exitFullscreen", {
      configurable: true,
      writable: true,
      value: exit,
    });
    expect(setWindowFullscreen(true)).toBe(true);
    expect(req).toHaveBeenCalledTimes(1);

    Object.defineProperty(document, "fullscreenElement", { configurable: true, get: () => document.documentElement });
    expect(setWindowFullscreen(false)).toBe(true);
    expect(exit).toHaveBeenCalledTimes(1);
  });

  it("3. ág: ha egyik sincs, false-t ad hiba nélkül (a réteg kitölti az ablakot)", () => {
    window.aetherWindowFullscreen = undefined;
    Object.defineProperty(document.documentElement, "requestFullscreen", {
      configurable: true,
      writable: true,
      value: undefined,
    });
    Object.defineProperty(document, "exitFullscreen", {
      configurable: true,
      writable: true,
      value: undefined,
    });
    Object.defineProperty(document, "fullscreenElement", { configurable: true, get: () => null });
    expect(setWindowFullscreen(true)).toBe(false);
    expect(setWindowFullscreen(false)).toBe(false);
  });
});

describe("Analóg teljes képernyős mód és rendes nézet változásai", () => {
  let container: HTMLDivElement;
  let root: Root;
  let rafCallbacks: Map<number, FrameRequestCallback>;
  let nextRafId: number;
  let now: number;
  let sent: ClientMessage[];

  beforeAll(() => {
    const code = fs.readFileSync(path.resolve(GUI5, "../gui_i18n.js"), "utf8");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(code, sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  });

  beforeEach(() => {
    localStorage.clear();
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    rafCallbacks = new Map();
    nextRafId = 1;
    now = 10_000;
    sent = [];

    vi.spyOn(wsSession, "subscribeSpectrum").mockImplementation((l: (m: SpectrumMessage) => void) => {
      void l;
      return () => {};
    });
    vi.spyOn(wsSession, "sendEngineMessage").mockImplementation((m) => {
      sent.push(m);
      return true;
    });
    vi.spyOn(window, "requestAnimationFrame").mockImplementation((cb) => {
      const id = nextRafId++;
      rafCallbacks.set(id, cb);
      return id;
    });
    vi.spyOn(window, "cancelAnimationFrame").mockImplementation((id) => {
      rafCallbacks.delete(id);
    });
    vi.spyOn(performance, "now").mockImplementation(() => now);

    useAppStore.setState({ lang: "hu", connectionPhase: "connected", occluded: false, activeView: "sound", gfxMode: "full" });
    useDspStore.setState({
      stageMode: "analog",
      analogMachine: "reel",
      analogStyles: { reel: "photo", tt: "photo", vu: "photo", led: "card" },
      vuRef: -14,
    });
    usePlayerStore.setState({
      volumeAvailable: true,
      volumeLevel: 0.62,
      volumeMuted: false,
      media: {
        ...usePlayerStore.getState().media,
        available: true,
        live: false,
        playing: true,
        title: "Hajnali vonat",
        artist: "Kőrösi Anna Trió",
        position: 115,
        positionAtMs: Date.now(),
        duration: 307,
        can: { play: true, pause: true, next: true, previous: true, seek: true },
        fmt: { rate: 96000, bits: 24 },
      },
    });
  });

  afterEach(() => {
    vi.useRealTimers();
    act(() => root.unmount());
    container.remove();
    vi.restoreAllMocks();
  });

  function runFrames(count: number) {
    for (let i = 0; i < count; i++) {
      const entries = [...rafCallbacks.entries()];
      if (entries.length === 0) break;
      rafCallbacks.clear();
      now += 35;
      for (const [, cb] of entries) {
        act(() => cb(now));
      }
    }
  }

  const q = (id: string) => document.querySelector<HTMLElement>(`[data-testid="${id}"]`);

  it("belépés és kilépés minden módon: gomb, F11, dupla kattintás, Esc, Kilépés gomb, fullscreenchange, aether-fullscreen-exit", () => {
    act(() => root.render(<AnalogStage />));
    expect(q("analog-fullscreen")).toBeNull();

    // 1. Gomb → Kilépés gomb (fókusz visszatér a belépő gombra)
    const enterBtn = q("btn-analog-fullscreen") as HTMLButtonElement;
    act(() => enterBtn.click());
    const dlg = q("analog-fullscreen")!;
    expect(dlg).not.toBeNull();
    expect(dlg.getAttribute("role")).toBe("dialog");
    expect(dlg.getAttribute("aria-label")).toBe("Analóg gép teljes képernyőn");

    act(() => q("btn-analog-fs-exit")!.click());
    expect(q("analog-fullscreen")).toBeNull();
    expect(document.activeElement).toBe(enterBtn);

    // 2. F11 → Esc
    act(() => window.dispatchEvent(new KeyboardEvent("keydown", { key: "F11", bubbles: true })));
    expect(q("analog-fullscreen")).not.toBeNull();
    act(() => window.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape", bubbles: true })));
    expect(q("analog-fullscreen")).toBeNull();
    expect(document.activeElement).toBe(enterBtn);

    // 3. F11 → F11
    act(() => window.dispatchEvent(new KeyboardEvent("keydown", { key: "F11", bubbles: true })));
    expect(q("analog-fullscreen")).not.toBeNull();
    act(() => window.dispatchEvent(new KeyboardEvent("keydown", { key: "F11", bubbles: true })));
    expect(q("analog-fullscreen")).toBeNull();

    // 4. Dupla kattintás a gépen → dupla kattintás a teljes képernyős gépen
    act(() => q("analog-drawing")!.dispatchEvent(new MouseEvent("dblclick", { bubbles: true })));
    expect(q("analog-fullscreen")).not.toBeNull();
    act(() => q("analog-fs-drawing")!.dispatchEvent(new MouseEvent("dblclick", { bubbles: true })));
    expect(q("analog-fullscreen")).toBeNull();

    // 5. Rendszer-kilépés: fullscreenchange (fullscreenElement === null)
    act(() => enterBtn.click());
    expect(q("analog-fullscreen")).not.toBeNull();
    act(() => document.dispatchEvent(new Event("fullscreenchange")));
    expect(q("analog-fullscreen")).toBeNull();

    // 6. Natív rendszer-kilépés: aether-fullscreen-exit
    act(() => enterBtn.click());
    expect(q("analog-fullscreen")).not.toBeNull();
    act(() => window.dispatchEvent(new Event("aether-fullscreen-exit")));
    expect(q("analog-fullscreen")).toBeNull();
  });

  it("elhalványulás időzítője (hamis órával): 3 s után eltűnik, mozdításra visszajön, szünetben és sáv-fókuszban nem tűnik el", () => {
    vi.useFakeTimers();
    act(() => root.render(<AnalogStage />));
    act(() => q("btn-analog-fullscreen")!.click());

    const dlg = q("analog-fullscreen")!;
    const bar = q("analog-fs-bar")!;
    expect(bar.dataset.hidden).toBeUndefined();
    expect(dlg.dataset.idle).toBeUndefined();

    // 2,9 s után még látszik
    act(() => vi.advanceTimersByTime(FULLSCREEN_IDLE_MS - 100));
    expect(bar.dataset.hidden).toBeUndefined();

    // 3,0 s után elhalványul, kurzor rejtett
    act(() => vi.advanceTimersByTime(150));
    expect(bar.dataset.hidden).toBe("true");
    expect(dlg.dataset.idle).toBe("true");

    // Egérmozdításra azonnal visszajön
    act(() => dlg.dispatchEvent(new MouseEvent("mousemove", { bubbles: true })));
    expect(bar.dataset.hidden).toBeUndefined();
    expect(dlg.dataset.idle).toBeUndefined();

    // Ha a fókusz a sávon belül van, 5 s után sem tűnik el
    const playBtn = q("analog-fs-play")!;
    act(() => playBtn.focus());
    act(() => vi.advanceTimersByTime(FULLSCREEN_IDLE_MS + 2000));
    expect(bar.dataset.hidden).toBeUndefined();

    // Fókusz elvétele után újra elhalványul 3 s múlva
    act(() => dlg.focus());
    act(() => vi.advanceTimersByTime(FULLSCREEN_IDLE_MS + 50));
    expect(bar.dataset.hidden).toBe("true");

    // Szünetben azonnal visszajön és nem tűnik el
    act(() =>
      usePlayerStore.setState({
        media: { ...usePlayerStore.getState().media, playing: false },
      })
    );
    expect(bar.dataset.hidden).toBeUndefined();
    act(() => vi.advanceTimersByTime(FULLSCREEN_IDLE_MS + 2000));
    expect(bar.dataset.hidden).toBeUndefined();
  });

  it("egérkattintás utáni fókusz nem tartja kint a sávot, billentyűzetes fókusz igen", () => {
    vi.useFakeTimers();
    act(() => root.render(<AnalogStage />));
    act(() => q("btn-analog-fullscreen")!.click());
    const bar = q("analog-fs-bar")!;
    const btn = q("analog-fs-next")!;
    const real = btn.matches.bind(btn);
    let keyboard = false;
    btn.matches = ((s: string) => (s === ":focus-visible" ? keyboard : real(s))) as typeof btn.matches;

    act(() => btn.focus());
    act(() => vi.advanceTimersByTime(FULLSCREEN_IDLE_MS + 50));
    expect(bar.dataset.hidden).toBe("true");

    keyboard = true;
    act(() => btn.blur());
    act(() => btn.focus());
    act(() => vi.advanceTimersByTime(FULLSCREEN_IDLE_MS + 2000));
    expect(bar.dataset.hidden).toBeUndefined();
  });

  it("a natív ablak F11-e (aether-fullscreen-enter) is megnyitja a réteget", () => {
    act(() => root.render(<AnalogStage />));
    expect(q("analog-fullscreen")).toBeNull();
    act(() => void window.dispatchEvent(new Event("aether-fullscreen-enter")));
    expect(q("analog-fullscreen")).not.toBeNull();
    act(() => void window.dispatchEvent(new Event("aether-fullscreen-exit")));
    expect(q("analog-fullscreen")).toBeNull();
  });

  it("a kijelző lejátszás közben ébren marad, szünetben és kilépéskor nem", () => {
    const awake = vi.fn();
    window.aetherKeepDisplayAwake = awake;
    try {
      act(() => root.render(<AnalogStage />));
      expect(awake).not.toHaveBeenCalled();
      act(() => q("btn-analog-fullscreen")!.click());
      expect(awake).toHaveBeenLastCalledWith(true);
      act(() => usePlayerStore.setState({ media: { ...usePlayerStore.getState().media, playing: false } }));
      expect(awake).toHaveBeenLastCalledWith(false);
      act(() => usePlayerStore.setState({ media: { ...usePlayerStore.getState().media, playing: true } }));
      expect(awake).toHaveBeenLastCalledWith(true);
      act(() => q("btn-analog-fs-exit")!.click());
      expect(awake).toHaveBeenLastCalledWith(false);
    } finally {
      window.aetherKeepDisplayAwake = undefined;
    }
  });

  it("teljes képernyő alatt a rendes nézet hurka áll (csak egy rAF fut egyszerre, a háttérbeli orsó nem mozdul)", () => {
    act(() => root.render(<AnalogStage />));
    runFrames(4);
    const mainRot = () =>
      (container.querySelector('[data-testid="analog-drawing"] [data-part="rot0"]') as HTMLElement | null)?.style.transform;
    const fsRot = () =>
      (document.querySelector('[data-testid="analog-fs-drawing"] [data-part="rot0"]') as HTMLElement | null)?.style.transform;

    // Belépés előtt mozog a rendes nézet
    const beforeEnter = mainRot();
    runFrames(3);
    expect(mainRot()).not.toBe(beforeEnter);

    // Belépés teljes képernyőbe
    act(() => q("btn-analog-fullscreen")!.click());
    const frozenMain = mainRot();
    runFrames(1);
    const fsStart = fsRot();
    // Teljes képernyő közben pontosan egy rAF aktív, a teljes képernyős orsó forog, a rendes nézeté áll
    expect(rafCallbacks.size).toBe(1);
    runFrames(5);
    expect(rafCallbacks.size).toBe(1);
    expect(fsRot()).not.toBe(fsStart);
    expect(mainRot()).toBe(frozenMain);

    // Kilépés után a rendes nézet hurka újra elindul
    act(() => q("btn-analog-fs-exit")!.click());
    runFrames(4);
    expect(mainRot()).not.toBe(frozenMain);
  });

  it("Szóköz = lejátszás/szünet, Tab fókuszcsapda a dialóguson belül, vezérlősáv a meglévő media üzeneteket küldi", () => {
    act(() => root.render(<AnalogStage />));
    act(() => q("btn-analog-fullscreen")!.click());

    // Szóköz a dialóguson → media pause üzenet
    act(() => window.dispatchEvent(new KeyboardEvent("keydown", { key: " ", code: "Space", bubbles: true })));
    expect(sent.some((m) => m.type === "media" && (m as { action: string }).action === "pause")).toBe(true);

    // Előző / Következő gombok
    act(() => q("analog-fs-prev")!.click());
    act(() => q("analog-fs-next")!.click());
    expect(sent.some((m) => m.type === "media" && (m as { action: string }).action === "previous")).toBe(true);
    expect(sent.some((m) => m.type === "media" && (m as { action: string }).action === "next")).toBe(true);

    // Tab fókuszcsapda: az utolsó gombról Tab az elsőre ugrik, az elsőről Shift+Tab az utolsóra
    const exitBtn = q("btn-analog-fs-exit")!;
    const prevBtn = q("analog-fs-prev")!;
    act(() => exitBtn.focus());
    act(() => window.dispatchEvent(new KeyboardEvent("keydown", { key: "Tab", bubbles: true })));
    expect(document.activeElement).toBe(prevBtn);

    act(() => window.dispatchEvent(new KeyboardEvent("keydown", { key: "Tab", shiftKey: true, bubbles: true })));
    expect(document.activeElement).toBe(exitBtn);
  });

  it("a rajztól való eltérések: nincs sarokfelirat lejátszáskor, „?” súgó működik, nincs backdrop-filter a teljes képernyős sávon", () => {
    act(() => root.render(<AnalogStage />));
    runFrames(3);
    // 1. eltérés: normál lejátszáskor nincs bal alsó sarokfelirat
    expect(q("analog-panel")).toBeNull();

    // „?” gomb megnyitja a magyarázatot, Esc bezárja
    const infoBtn = q("btn-analog-info")!;
    const cap = q("analog-caption")!;
    expect(infoBtn.getAttribute("aria-expanded")).toBe("false");
    expect(cap.classList.contains("sr-only")).toBe(true);
    act(() => infoBtn.click());
    expect(infoBtn.getAttribute("aria-expanded")).toBe("true");
    expect(cap.classList.contains("sr-only")).toBe(false);
    act(() => window.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape", bubbles: true })));
    expect(infoBtn.getAttribute("aria-expanded")).toBe("false");

    // 3. eltérés: a teljes képernyős vezérlősáv tömör, nincs backdrop-filter az analog.css-ben
    const css = fs.readFileSync(path.resolve(GUI5, "src/styles/analog.css"), "utf8");
    expect(css).not.toMatch(/backdrop-filter\s*:/);
  });
});
