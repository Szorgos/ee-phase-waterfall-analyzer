/**
 * #114: a tekerősáv húzott pozíciója nem ragadhat be. A valódi PlayerBar és a valódi playerStore kapja a motor
 * status-üzeneteit (ingestServerMessage), a motor felé küldött üzeneteket elfogjuk.
 * A hiba: ha a csúszka a lenyomás és a felengedés között letiltódik (Stop, számváltás), a React a letiltott <input>-on
 * eldobja az onMouseUp-ot, és a húzott érték a következő számra is átment (pl. „3:38”, miközben a szám 3:22 hosszú).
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
import type { ClientMessage, ServerMessage } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const repoFile = (rel: string) => fs.readFileSync(path.resolve(process.cwd(), "..", rel), "utf8");

function track(title: string, duration: number, position: number, playing = true) {
  return {
    available: true,
    app: "Aqulify",
    title,
    artist: "Teszt",
    album: "Teszt",
    duration,
    position,
    playing,
    can: { play: !playing, pause: playing, next: true, previous: true, seek: true },
    art: "",
  };
}

describe("Tekerősáv: a húzott pozíció nem ragad be (#114)", () => {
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
    usePlayerStore.setState({ mediaSwitchPos: null, skipHoldUntil: 0, playHoldUntil: 0 });
    act(() => root.render(<PlayerBar />));
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    vi.useRealTimers();
    vi.restoreAllMocks();
  });

  const byId = (id: string) => document.querySelector<HTMLElement>(`[data-testid="${id}"]`)!;
  const slider = () => byId("player-seek") as HTMLInputElement;
  const status = (media: Record<string, unknown>) =>
    act(() => usePlayerStore.getState().ingestServerMessage({ type: "status", media } as unknown as ServerMessage));
  /** A csúszka mozgatása, ahogy a böngésző teszi húzáskor: új érték + natív input esemény. */
  const dragTo = (sec: number) =>
    act(() => {
      const el = slider();
      Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, String(sec));
      el.dispatchEvent(new Event("input", { bubbles: true }));
    });
  const fire = (target: EventTarget, ev: Event) =>
    act(() => {
      target.dispatchEvent(ev);
    });
  const seeks = () => sent.filter((m) => m.type === "media" && (m as { action?: string }).action === "seek");

  it("húzás közben Stop (a csúszka letiltódik), majd a következő szám: a kiírás az új számé", () => {
    status(track("A", 218, 200));
    dragTo(210);
    expect(byId("player-pos").textContent).toBe("3:30");

    status({ available: false });
    expect(slider().disabled).toBe(true);
    // a felengedés a letiltott csúszkára érkezik: a React ezt eldobja, az ablak viszont megkapja
    fire(slider(), new MouseEvent("mouseup", { bubbles: true }));

    status(track("B", 202, 1));
    expect(byId("player-pos").textContent).toBe("0:01");
    expect(byId("player-dur").textContent).toBe("3:22");
    expect(Number(slider().value)).toBeLessThanOrEqual(202);
    expect(Number(slider().value)).toBeLessThan(5);
    expect(seeks()).toHaveLength(0);
  });

  it("elengedéskor a régi hely egy rajzolásra sem villan fel", () => {
    status(track("A", 218, 200));
    dragTo(50);
    const drawn: number[] = [];
    const style = slider().style;
    const set = style.setProperty.bind(style);
    vi.spyOn(style, "setProperty").mockImplementation((name, value, prio) => {
      if (name === "--seek") drawn.push(Number(value) * 218);
      set(name, value, prio);
    });
    fire(slider(), new MouseEvent("mouseup", { bubbles: true }));
    expect(seeks()).toHaveLength(1);
    act(() => vi.advanceTimersByTime(250));
    expect(drawn.length).toBeGreaterThan(0);
    expect(Math.max(...drawn)).toBeLessThan(51);
  });

  it("letiltás alatt elveszett felengedés nélkül is: a letiltás magában elengedi a húzást", () => {
    status(track("A", 218, 200));
    dragTo(210);
    status({ available: false });
    status(track("A", 218, 0));
    expect(byId("player-pos").textContent).toBe("0:00");
  });

  it("számváltás húzás közben (letiltás nélkül): az új szám pozíciója látszik, tekerés nem megy ki", () => {
    status(track("A", 218, 100));
    dragTo(150);
    status(track("B", 202, 2));
    expect(byId("player-pos").textContent).toBe("0:02");
    expect(seeks()).toHaveLength(0);
  });

  it("megszakított húzás (touchcancel / pointercancel / az ablak elveszti a fókuszt): a húzás elengedődik", () => {
    status(track("A", 218, 60, false));
    for (const ev of [new Event("touchcancel"), new Event("pointercancel"), new Event("blur")]) {
      dragTo(150);
      expect(byId("player-pos").textContent).toBe("2:30");
      fire(window, ev);
      expect(byId("player-pos").textContent).toBe("1:00");
    }
    expect(seeks()).toHaveLength(0);
  });

  it("rendes húzás és felengedés: egyetlen tekerés megy ki a végső értékkel", () => {
    status(track("A", 218, 60, false));
    dragTo(90);
    dragTo(100);
    fire(slider(), new MouseEvent("mouseup", { bubbles: true }));
    const s = seeks();
    expect(s).toHaveLength(1);
    expect((s[0] as { position?: number }).position).toBe(100);
    expect(byId("player-pos").textContent).toBe("1:40");
  });

  it("billentyűvel: a nyíl mozgat, a felengedés teker; mozgatás nélküli billentyű nem teker", () => {
    status(track("A", 218, 60, false));
    fire(slider(), new KeyboardEvent("keyup", { key: "Tab", bubbles: true }));
    expect(seeks()).toHaveLength(0);
    dragTo(61);
    fire(slider(), new KeyboardEvent("keyup", { key: "ArrowRight", bubbles: true }));
    expect(seeks()).toHaveLength(1);
  });

  it("a kiírt pozíció nem lépheti túl a hosszt", () => {
    status(track("A", 202, 0, false));
    act(() => usePlayerStore.setState({ media: { ...usePlayerStore.getState().media, position: 219 } }));
    expect(byId("player-pos").textContent).toBe("3:22");
  });
});
