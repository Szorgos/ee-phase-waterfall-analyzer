// @vitest-environment jsdom
/**
 * Rejtett / takart ablak: a valódi munkamenet (session → client → spectrumGate) hamis WebSocketen. Azt nézi,
 * mi megy ki a motornak, és mit kapnak a grafikonok.
 */
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { useToolsStore } from "@/store/toolsStore";
import type { SpectrumMessage } from "./protocol";
import { getLastSpectrum, startEngineSession, stopEngineSession, subscribeSpectrum } from "./session";
import { SPECTRUM_PAUSE_DELAY_MS } from "./spectrumGate";

class FakeSocket {
  static all: FakeSocket[] = [];
  readyState = 0;
  sent: Array<Record<string, unknown>> = [];
  onopen: (() => void) | null = null;
  onmessage: ((ev: { data: string }) => void) | null = null;
  onerror: (() => void) | null = null;
  onclose: (() => void) | null = null;
  constructor() {
    FakeSocket.all.push(this);
  }
  send(data: string) {
    this.sent.push(JSON.parse(data));
  }
  close() {
    if (this.readyState === 3) return;
    this.readyState = 3;
    this.onclose?.();
  }
  /** megnyílik, és az első `status`-szal a kliens igazolja a motort */
  accept() {
    this.readyState = 1;
    this.onopen?.();
    this.receive({ type: "status" });
  }
  receive(msg: unknown) {
    this.onmessage?.({ data: JSON.stringify(msg) });
  }
  subscribes() {
    return this.sent.filter((m) => m.type === "subscribe");
  }
}

const OFF = { type: "subscribe", spectrum: 0 };
const ON = { type: "subscribe", spectrum: 1, fps: 60 };

let docHidden = false;
function setHidden(hidden: boolean) {
  docHidden = hidden;
  document.dispatchEvent(new Event("visibilitychange"));
}
const socket = () => FakeSocket.all.at(-1)!;

describe("spektrum szüneteltetése nem látható ablaknál", () => {
  beforeEach(() => {
    vi.useFakeTimers();
    vi.stubGlobal("WebSocket", FakeSocket);
    Object.defineProperty(document, "hidden", { configurable: true, get: () => docHidden });
    docHidden = false;
    FakeSocket.all = [];
    startEngineSession();
    socket().accept();
  });

  afterEach(() => {
    window.aqSetOccluded?.(false);
    stopEngineSession();
    vi.unstubAllGlobals();
    vi.useRealTimers();
  });

  it("látható ablaknál semmit nem küld", () => {
    vi.advanceTimersByTime(5000);
    expect(socket().subscribes()).toEqual([]);
  });

  it("rejtéskor késleltetve egy lemondás, láthatóvá váláskor azonnal visszakérés", () => {
    setHidden(true);
    vi.advanceTimersByTime(SPECTRUM_PAUSE_DELAY_MS - 1);
    expect(socket().subscribes()).toEqual([]);
    vi.advanceTimersByTime(1);
    expect(socket().subscribes()).toEqual([OFF]);
    setHidden(true);
    vi.advanceTimersByTime(10_000);
    expect(socket().subscribes()).toEqual([OFF]);
    setHidden(false);
    expect(socket().subscribes()).toEqual([OFF, ON]);
  });

  it("a natív takarás-jelzés ugyanígy hat", () => {
    window.aqSetOccluded!(true);
    vi.advanceTimersByTime(SPECTRUM_PAUSE_DELAY_MS);
    expect(socket().subscribes()).toEqual([OFF]);
    window.aqSetOccluded!(false);
    expect(socket().subscribes()).toEqual([OFF, ON]);
  });

  it("amíg az egyik ok fennáll, nem kéri vissza", () => {
    window.aqSetOccluded!(true);
    setHidden(true);
    vi.advanceTimersByTime(SPECTRUM_PAUSE_DELAY_MS);
    setHidden(false);
    expect(socket().subscribes()).toEqual([OFF]);
    window.aqSetOccluded!(false);
    expect(socket().subscribes()).toEqual([OFF, ON]);
  });

  it("gyors ki-be váltásnál nem megy ki üzenet", () => {
    for (let i = 0; i < 20; i++) {
      setHidden(true);
      vi.advanceTimersByTime(200);
      setHidden(false);
      vi.advanceTimersByTime(200);
    }
    vi.advanceTimersByTime(5000);
    expect(socket().subscribes()).toEqual([]);
  });

  it("újracsatlakozáskor rejtett ablaknál újra lemond", () => {
    setHidden(true);
    vi.advanceTimersByTime(SPECTRUM_PAUSE_DELAY_MS);
    socket().close();
    vi.advanceTimersByTime(5000);
    expect(FakeSocket.all.length).toBe(2);
    socket().accept();
    expect(socket().subscribes()).toEqual([OFF]);
    setHidden(false);
    expect(socket().subscribes()).toEqual([OFF, ON]);
  });

  it("kapcsolat nélkül rejtve, visszatérve az új kapcsolaton nincs fölösleges üzenet", () => {
    socket().close();
    setHidden(true);
    vi.advanceTimersByTime(SPECTRUM_PAUSE_DELAY_MS);
    setHidden(false);
    vi.advanceTimersByTime(5000);
    socket().accept();
    expect(socket().subscribes()).toEqual([]);
  });

  it("lemondás után a grafikonok csendet kapnak, nem a régi képet", () => {
    const seen: SpectrumMessage[] = [];
    const unsub = subscribeSpectrum((m) => seen.push(m));
    socket().receive({ type: "spectrum", levels: [0.5, 0.7], peak: -3, rms_l: -10, peak_l: -4, gr: 2, bh: -20 });
    setHidden(true);
    vi.advanceTimersByTime(SPECTRUM_PAUSE_DELAY_MS);
    const silent = { type: "spectrum", levels: [], peak: -90, rms_l: -120, peak_l: -120, gr: 0, bh: -100 };
    expect(seen.at(-1)).toEqual(silent);
    expect(getLastSpectrum()).toEqual(silent);
    unsub();
  });

  it("szobamérés közben rejtve: csak a spektrumot mondja le, a mérés üzenetei tovább érkeznek", () => {
    socket().receive({ type: "measurement_started" });
    const before = socket().sent.length;
    setHidden(true);
    vi.advanceTimersByTime(SPECTRUM_PAUSE_DELAY_MS);
    expect(socket().sent.slice(before)).toEqual([OFF]);
    socket().receive({ type: "measurement_progress", progress: 0.5, step_id: "sweep_playback" });
    expect(useToolsStore.getState().room.sweepRunning).toBe(true);
    expect(useToolsStore.getState().room.sweepProgress).toBe(0.5);
  });

  it("leállított munkamenet után nem küld", () => {
    const sock = socket();
    setHidden(true);
    stopEngineSession();
    vi.advanceTimersByTime(5000);
    expect(sock.subscribes()).toEqual([]);
  });
});
