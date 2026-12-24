import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import {
  AqulifyWsClient,
  DEFAULT_WS_PORTS,
  RECONNECT_SCAN_MS,
  RECONNECT_VERIFIED_MS,
  VERIFY_TIMEOUT_MS,
  buildWsUrl,
  resolveWsPortsFromLocation,
} from "./client";
import { openedWithoutKey, resolveLocalKey } from "./localKey";
import type { ConnectionPhase, ServerMessage } from "./protocol";

class FakeWebSocket {
  public readyState = 0; // CONNECTING
  public sent: string[] = [];
  public onopen: (() => void) | null = null;
  public onmessage: ((ev: { data: string }) => void) | null = null;
  public onerror: (() => void) | null = null;
  public onclose: (() => void) | null = null;
  public readonly url: string;

  constructor(url: string) {
    this.url = url;
  }

  public triggerOpen(): void {
    this.readyState = 1; // OPEN
    this.onopen?.();
  }

  public triggerMessage(payload: unknown): void {
    this.onmessage?.({ data: JSON.stringify(payload) });
  }

  public send(data: string): void {
    this.sent.push(data);
  }

  public close(): void {
    if (this.readyState === 3) return;
    this.readyState = 3; // CLOSED
    this.onclose?.();
  }
}

describe("AqulifyWsClient protokoll és portpásztázás", () => {
  beforeEach(() => {
    vi.useFakeTimers();
  });

  afterEach(() => {
    vi.useRealTimers();
  });

  it("helyes alap portlistát és ?ws_port felülírást ad", () => {
    expect(resolveWsPortsFromLocation("")).toEqual([...DEFAULT_WS_PORTS]);
    expect(resolveWsPortsFromLocation("?ws_port=47899")).toEqual([47899]);
    expect(resolveWsPortsFromLocation("?ws_port=99")).toEqual([...DEFAULT_WS_PORTS]);
  });

  it("helyes relay URL-t képez távoli célpont esetén", () => {
    expect(buildWsUrl(47810, null)).toBe("ws://127.0.0.1:47810");
    expect(buildWsUrl(47810, "local")).toBe("ws://127.0.0.1:47810");
    expect(buildWsUrl(47810, "pi-studio")).toBe("ws://127.0.0.1:47810/relay?target=pi-studio");
  });

  it("csatlakozáskor kézfogást küld és state üzenetre hitelesít", () => {
    const sockets: FakeWebSocket[] = [];
    const phases: Array<[ConnectionPhase, number | null]> = [];
    const messages: ServerMessage[] = [];

    const client = new AqulifyWsClient({
      ports: [47810, 47811],
      appVersion: "4.0.2",
      webSocketFactory: (url) => {
        const s = new FakeWebSocket(url);
        sockets.push(s);
        return s as unknown as WebSocket;
      },
      onPhaseChange: (phase, port) => phases.push([phase, port]),
      onMessage: (msg) => messages.push(msg),
    });

    client.start();
    expect(sockets).toHaveLength(1);
    expect(sockets[0]!.url).toBe("ws://127.0.0.1:47810");

    sockets[0]!.triggerOpen();
    const sentTypes = sockets[0]!.sent.map((s) => (JSON.parse(s) as { type: string }).type);
    expect(sentTypes).toEqual(["hello", "targets", "get_multiout", "get_audio_opts"]);

    sockets[0]!.triggerMessage({ type: "state", version: "4.0.2" });
    expect(phases.at(-1)).toEqual(["connected", 47810]);
    expect(messages).toHaveLength(1);

    // Hitelesített kapcsolat megszakadása után 3000 ms múlva ugyanarra a portra próbál újra
    sockets[0]!.close();
    expect(phases.at(-1)).toEqual(["disconnected", null]);
    vi.advanceTimersByTime(RECONNECT_VERIFIED_MS - 1);
    expect(sockets).toHaveLength(1);
    vi.advanceTimersByTime(1);
    expect(sockets).toHaveLength(2);
    expect(sockets[1]!.url).toBe("ws://127.0.0.1:47810");

    client.stop();
  });

  it("2,5 mp verifikációs időtúllépés után 150 ms múlva lép a következő portra", () => {
    const sockets: FakeWebSocket[] = [];
    const client = new AqulifyWsClient({
      ports: [47810, 47811],
      webSocketFactory: (url) => {
        const s = new FakeWebSocket(url);
        sockets.push(s);
        return s as unknown as WebSocket;
      },
    });

    client.start();
    sockets[0]!.triggerOpen();

    // Nem érkezik state/status/spectrum
    vi.advanceTimersByTime(VERIFY_TIMEOUT_MS);
    expect(sockets[0]!.readyState).toBe(3);

    vi.advanceTimersByTime(RECONNECT_SCAN_MS);
    expect(sockets).toHaveLength(2);
    expect(sockets[1]!.url).toBe("ws://127.0.0.1:47811");

    client.stop();
  });
});

describe("A motor helyi kulcsa", () => {
  const KEY = "0123456789abcdef".repeat(4);
  const OTHER = "f".repeat(64);
  const clear = () => {
    delete window.__aqBridgeKey;
    window.sessionStorage.clear();
    window.localStorage.clear();
    window.history.replaceState(null, "", "/index.html?ws_port=47899");
  };
  beforeEach(clear);
  afterEach(clear);

  const firstUrl = (targetId: string | null = null): string => {
    const urls: string[] = [];
    const client = new AqulifyWsClient({
      ports: [47810],
      targetId,
      webSocketFactory: (url) => {
        urls.push(url);
        return new FakeWebSocket(url) as unknown as WebSocket;
      },
    });
    client.start();
    client.stop();
    return urls[0]!;
  };

  it("kulcs nélkül a cím a régi", () => {
    expect(resolveLocalKey()).toBeNull();
    expect(firstUrl()).toBe("ws://127.0.0.1:47810");
  });

  it("a saját ablaktól kapott kulcs a helyi és a relay címbe is bekerül", () => {
    window.__aqBridgeKey = KEY;
    expect(firstUrl()).toBe(`ws://127.0.0.1:47810/?key=${KEY}`);
    expect(firstUrl("pi-studio")).toBe(`ws://127.0.0.1:47810/relay?target=pi-studio&key=${KEY}`);
  });

  it("az indítólaptól kapott kulcs kikerül a címből, és újratöltés után is megvan", () => {
    window.history.replaceState(null, "", `/index.html?ws_port=47899#aqkey=${KEY}`);
    expect(firstUrl()).toBe(`ws://127.0.0.1:47810/?key=${KEY}`);
    expect(window.location.hash).toBe("");
    expect(window.location.search).toBe("?ws_port=47899");
    expect(resolveLocalKey()).toBe(KEY);
    expect(JSON.stringify({ ...window.localStorage })).not.toContain(KEY);
  });

  it("az újonnan megnyitott lap kulcsa felülírja a korábbit", () => {
    window.sessionStorage.setItem("aq_bridge_key", OTHER);
    window.history.replaceState(null, "", `/index.html#aqkey=${KEY}`);
    expect(resolveLocalKey()).toBe(KEY);
    expect(resolveLocalKey()).toBe(KEY);
  });

  it("a kulcs csak a motor saját portjaira és a címben megadott portra megy, a 8080-ra nem", () => {
    window.__aqBridgeKey = KEY;
    const visit = (ports?: readonly number[]): string[] => {
      vi.useFakeTimers();
      const urls: string[] = [];
      const client = new AqulifyWsClient({
        ports,
        webSocketFactory: (url) => {
          urls.push(url);
          const s = new FakeWebSocket(url);
          setTimeout(() => s.close(), 0);   // egyik port sem válaszol: végigjárja a listát
          return s as unknown as WebSocket;
        },
      });
      client.start();
      vi.advanceTimersByTime(1400);
      client.stop();
      vi.useRealTimers();
      return urls;
    };
    window.history.replaceState(null, "", "/index.html");
    const all = visit();
    expect(all.slice(0, 5)).toEqual([47810, 47811, 47812, 47813, 47814].map((p) => `ws://127.0.0.1:${p}/?key=${KEY}`));
    expect(all[5]).toBe("ws://127.0.0.1:8080");
    expect(all.filter((u) => u.includes(":8080")).some((u) => u.includes("key="))).toBe(false);
    expect(visit([9000])[0]).toBe("ws://127.0.0.1:9000");
    window.history.replaceState(null, "", "/index.html?ws_port=47892");
    expect(visit()[0]).toBe(`ws://127.0.0.1:47892/?key=${KEY}`);
  });

  it("csak a fájlból, kulcs nélkül megnyitott lap jelez", () => {
    expect(openedWithoutKey()).toBe(false);
    expect(openedWithoutKey("file:")).toBe(true);
    window.__aqBridgeKey = KEY;
    expect(openedWithoutKey("file:")).toBe(false);
  });

  it("hibás alakú kulcsot nem küld", () => {
    window.__aqBridgeKey = "abc&target=x";
    window.history.replaceState(null, "", "/index.html#aqkey=1234");
    window.sessionStorage.setItem("aq_bridge_key", KEY.toUpperCase());
    expect(firstUrl()).toBe("ws://127.0.0.1:47810");
  });
});
