/**
 * Lejátszósáv hangerőcsúszka (felhasználói kérés, 2026-12-10): a valódi PlayerBar és a valódi playerStore, a motor
 * felé küldött set_volume üzenetek elfogásával. A görgő 1 %-ot lép, és gyors görgetésnél a 60 ms-os ritkítás miatt
 * nem megy ki minden lépés külön üzenetben, de az utolsó érték mindig.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { PlayerBar } from "@/components/PlayerBar";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { useStreamerStore } from "@/store/streamerStore";
import type { ClientMessage } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const repoFile = (rel: string) => fs.readFileSync(path.resolve(process.cwd(), "..", rel), "utf8");

describe("Lejátszósáv hangerőcsúszka", () => {
  let container: HTMLDivElement;
  let root: Root;
  let sent: ClientMessage[];

  beforeAll(() => {
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(repoFile("gui_i18n.js"), sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  });

  beforeEach(() => {
    vi.useFakeTimers();
    localStorage.clear();
    sent = [];
    vi.spyOn(wsSession, "sendEngineMessage").mockImplementation((m) => {
      sent.push(m);
      return true;
    });
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    useAppStore.setState({ lang: "hu", activeTargetId: "local", connectionPhase: "connected", activeView: "cover" });
    useStreamerStore.getState().reset();
    usePlayerStore.setState({ volumeAvailable: true, volumeLevel: 0.4, volumeMuted: false });
    act(() => root.render(<PlayerBar />));
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    vi.useRealTimers();
    vi.restoreAllMocks();
  });

  const byId = (id: string) => document.querySelector<HTMLElement>(`[data-testid="${id}"]`)!;
  const levels = () => sent.filter((m) => m.type === "set_volume").map((m) => (m as { level?: number }).level);
  const wheel = (el: HTMLElement, deltaY: number) => {
    const ev = new WheelEvent("wheel", { deltaY, bubbles: true, cancelable: true });
    act(() => {
      el.dispatchEvent(ev);
    });
    return ev;
  };

  it("a csúszka a nagyobb, saját stílusú változat, és a kitöltése a hangerőt követi", () => {
    const slider = byId("player-volume-slider") as HTMLInputElement;
    expect(slider.classList.contains("aq-volume-range")).toBe(true);
    // fix px: a gyökér betűmérete 13 px, így a rem-alapú szélesség (a régi w-24) csak 78 px volt
    expect(slider.classList.contains("w-[144px]")).toBe(true);
    expect(slider.value).toBe("40");
    expect(slider.style.getPropertyValue("--vol")).toBe("0.4");
  });

  it("görgő a csúszkán: lépésenként 1 %, és a görgetés nem gördíti az oldalt", () => {
    const slider = byId("player-volume-slider");
    const ev = wheel(slider, -100);
    expect(ev.defaultPrevented).toBe(true);
    expect(levels()).toEqual([0.41]);
    expect(usePlayerStore.getState().volumeLevel).toBe(0.41);
    expect(byId("player-volume-pct").textContent).toBe("41%");

    act(() => vi.advanceTimersByTime(100));
    wheel(slider, 120);
    expect(levels()).toEqual([0.41, 0.4]);
    expect(byId("player-volume-pct").textContent).toBe("40%");
  });

  it("gyors görgetés: ritkított üzenetek, de a végső érték kimegy és meg is marad", () => {
    const slider = byId("player-volume-slider");
    for (let i = 0; i < 5; i++) wheel(slider, -100); // 60 ms-on belül öt lépés
    expect(byId("player-volume-pct").textContent).toBe("45%");
    expect(levels()).toEqual([0.41]); // a többi a ritkító időzítőre vár
    act(() => vi.advanceTimersByTime(60));
    expect(levels()).toEqual([0.41, 0.45]);
    expect(usePlayerStore.getState().volumeLevel).toBe(0.45);
    act(() => vi.advanceTimersByTime(400)); // a helyi húzás-zár elenged, a tároló értéke látszik
    expect(byId("player-volume-pct").textContent).toBe("45%");
  });

  it("a görgő a határokon megáll, és a némítás gombján is működik", () => {
    act(() => usePlayerStore.setState({ volumeLevel: 1 }));
    wheel(byId("player-mute"), -100);
    expect(levels()).toEqual([1]);
    act(() => vi.advanceTimersByTime(400));
    act(() => usePlayerStore.setState({ volumeLevel: 0 }));
    wheel(byId("player-volume-slider"), 100);
    expect(levels()).toEqual([1, 0]);
  });

  it("kapcsolat nélkül a görgő nem küld és nem fogja meg az oldal görgetését", () => {
    act(() => useAppStore.setState({ connectionPhase: "connecting" }));
    const ev = wheel(byId("player-volume-slider"), -100);
    expect(ev.defaultPrevented).toBe(false);
    expect(levels()).toEqual([]);
  });

  it("a hangerő dobozán kívül (kimenetválasztó, tekerősáv) a görgő nem állít hangerőt", () => {
    wheel(byId("player-seek"), -100);
    expect(levels()).toEqual([]);
  });
});
