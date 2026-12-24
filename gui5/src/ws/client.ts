import { resolveLocalKey } from "./localKey";
import type { ClientMessage, ConnectionPhase, ServerMessage, SpectrumMessage } from "./protocol";

export const DEFAULT_WS_PORTS = [47810, 47811, 47812, 47813, 47814, 8080] as const;
/** A motor saját tartománya. A 8080 végső tartalék, gyakran más programé: oda a helyi kulcs nem mehet. */
export const LOCAL_KEY_PORTS: readonly number[] = [47810, 47811, 47812, 47813, 47814];
export const VERIFY_TIMEOUT_MS = 2500;
export const RECONNECT_VERIFIED_MS = 3000;
export const RECONNECT_SCAN_MS = 150;
export const RECONNECT_CYCLE_MS = 1500;

export interface AqulifyWsClientOptions {
  ports?: readonly number[];
  appVersion?: string;
  targetId?: string | null;
  /** A motor helyi kulcsa; alapból a saját ablaktól vagy az indítólaptól (localKey.ts) */
  localKey?: string | null;
  webSocketFactory?: (url: string) => WebSocket;
  onPhaseChange?: (phase: ConnectionPhase, port: number | null) => void;
  onMessage?: (msg: ServerMessage) => void;
  onSpectrum?: (msg: SpectrumMessage) => void;
  /** Motor → felület bináris keret (R0: a mért IR `AEIR` kerete, csak kérésre) */
  onBinary?: (data: ArrayBuffer) => void;
}

/** A címben (?ws_port=47899) kifejezetten megadott port, vagy null. */
export function explicitWsPort(search?: string): number | null {
  const qs = search ?? (typeof window !== "undefined" ? window.location.search : "");
  if (qs) {
    const params = new URLSearchParams(qs);
    const raw = params.get("ws_port");
    if (raw) {
      const parsed = Number.parseInt(raw, 10);
      if (Number.isInteger(parsed) && parsed >= 1024 && parsed <= 65535) {
        return parsed;
      }
    }
  }
  return null;
}

/**
 * URL query (?ws_port=47899) feldolgozása izolált tesztmotorhoz.
 * Alaphelyzetben az alapértelmezett portlistát adja vissza.
 */
export function resolveWsPortsFromLocation(search?: string): number[] {
  const port = explicitWsPort(search);
  return port !== null ? [port] : [...DEFAULT_WS_PORTS];
}

/** Mehet-e a helyi kulcs erre a portra: a motor saját tartománya vagy a címben megadott port. */
export function localKeyAllowed(port: number, search?: string): boolean {
  return LOCAL_KEY_PORTS.includes(port) || port === explicitWsPort(search);
}

export function buildWsUrl(port: number, targetId: string | null, localKey: string | null = null): string {
  const host = "127.0.0.1";
  if (targetId && targetId !== "local") {
    return `ws://${host}:${port}/relay?target=${encodeURIComponent(targetId)}${localKey ? `&key=${localKey}` : ""}`;
  }
  return `ws://${host}:${port}${localKey ? `/?key=${localKey}` : ""}`;
}

export class AqulifyWsClient {
  private readonly ports: number[];
  private readonly appVersion: string;
  private readonly localKey: string | null;
  private readonly wsFactory: (url: string) => WebSocket;
  private readonly onPhaseChange?: (phase: ConnectionPhase, port: number | null) => void;
  private readonly onMessage?: (msg: ServerMessage) => void;
  private readonly onSpectrum?: (msg: SpectrumMessage) => void;
  private readonly onBinary?: (data: ArrayBuffer) => void;

  private ws: WebSocket | null = null;
  private portIndex = 0;
  private verifiedPort: number | null = null;
  private isVerified = false;
  private targetId: string | null;
  private stopped = true;
  private verifyTimer: ReturnType<typeof setTimeout> | null = null;
  private reconnectTimer: ReturnType<typeof setTimeout> | null = null;

  constructor(options: AqulifyWsClientOptions = {}) {
    this.ports = options.ports ? [...options.ports] : resolveWsPortsFromLocation();
    this.appVersion = options.appVersion ?? (typeof __AQULIFY_APP_VERSION__ === "string" ? __AQULIFY_APP_VERSION__ : "4.0.2");
    this.targetId = options.targetId ?? null;
    this.localKey = options.localKey !== undefined ? options.localKey : resolveLocalKey();
    this.wsFactory = options.webSocketFactory ?? ((url) => new WebSocket(url));
    this.onPhaseChange = options.onPhaseChange;
    this.onMessage = options.onMessage;
    this.onSpectrum = options.onSpectrum;
    this.onBinary = options.onBinary;
  }

  public start(): void {
    if (!this.stopped) return;
    this.stopped = false;
    this.connectCurrent();
  }

  public stop(): void {
    this.stopped = true;
    this.clearTimers();
    if (this.ws) {
      const sock = this.ws;
      this.ws = null;
      sock.onopen = null;
      sock.onmessage = null;
      sock.onerror = null;
      sock.onclose = null;
      try {
        sock.close();
      } catch {
        // Figyelmen kívül hagyható
      }
    }
    this.isVerified = false;
    this.onPhaseChange?.("disconnected", null);
  }

  public setTarget(targetId: string | null): void {
    const normalized = targetId === "local" ? null : targetId;
    if (this.targetId === normalized) return;
    this.targetId = normalized;
    if (!this.stopped) {
      this.clearTimers();
      this.closeSocketSilent();
      this.isVerified = false;
      this.connectCurrent();
    }
  }

  /** Azonnali újracsatlakozási kísérlet (pl. az offline sáv „Újrapróbálás” gombjáról) */
  public reconnectNow(): void {
    if (this.stopped) return;
    this.clearTimers();
    this.closeSocketSilent();
    this.isVerified = false;
    this.verifiedPort = null;
    this.portIndex = 0;
    this.connectCurrent();
  }

  public getActivePort(): number | null {
    return this.isVerified ? this.ports[this.portIndex] ?? null : null;
  }

  public send(msg: ClientMessage): boolean {
    if (!this.ws || this.ws.readyState !== 1 /* WebSocket.OPEN */) {
      return false;
    }
    try {
      this.ws.send(JSON.stringify(msg));
      return true;
    } catch {
      return false;
    }
  }

  /** Bináris keret küldése (AEIR / AEIS impulzusválasz-feltöltéshez) */
  public sendBinary(data: ArrayBuffer | Uint8Array): boolean {
    if (!this.ws || this.ws.readyState !== 1 /* WebSocket.OPEN */) {
      return false;
    }
    try {
      this.ws.send(data);
      return true;
    } catch {
      return false;
    }
  }

  private clearTimers(): void {
    if (this.verifyTimer !== null) {
      clearTimeout(this.verifyTimer);
      this.verifyTimer = null;
    }
    if (this.reconnectTimer !== null) {
      clearTimeout(this.reconnectTimer);
      this.reconnectTimer = null;
    }
  }

  private closeSocketSilent(): void {
    if (!this.ws) return;
    const sock = this.ws;
    this.ws = null;
    sock.onopen = null;
    sock.onmessage = null;
    sock.onerror = null;
    sock.onclose = null;
    try {
      sock.close();
    } catch {
      // Figyelmen kívül hagyható
    }
  }

  private connectCurrent(): void {
    if (this.stopped || this.ports.length === 0) return;
    this.clearTimers();
    this.closeSocketSilent();
    this.isVerified = false;

    const port = this.verifiedPort ?? this.ports[this.portIndex] ?? this.ports[0]!;
    const url = buildWsUrl(port, this.targetId, localKeyAllowed(port) ? this.localKey : null);
    this.onPhaseChange?.("connecting", port);

    let sock: WebSocket;
    try {
      sock = this.wsFactory(url);
    } catch {
      this.scheduleNext(false);
      return;
    }
    this.ws = sock;
    try {
      // A bináris keret (mért IR) ArrayBufferként érkezzen, ne Blobként
      sock.binaryType = "arraybuffer";
    } catch {
      // Tesztbeli ál-socketnél figyelmen kívül hagyható
    }

    sock.onopen = () => {
      if (this.ws !== sock || this.stopped) return;
      // Verifikációs időzítő: 2,5 másodpercen belül state/status/spectrum üzenetet várunk
      this.verifyTimer = setTimeout(() => {
        if (this.ws !== sock || this.isVerified) return;
        this.verifiedPort = null;
        try {
          sock.close();
        } catch {
          // Figyelmen kívül hagyható
        }
      }, VERIFY_TIMEOUT_MS);

      // Kézfogás és alap lekérdezések a protokoll szerint
      this.send({
        type: "hello",
        client: "gui5",
        app_version: this.appVersion,
        platform: "desktop",
      });
      this.send({ type: "targets" });
      this.send({ type: "get_multiout" });
      this.send({ type: "get_audio_opts" });
    };

    sock.onmessage = (event) => {
      if (this.ws !== sock || this.stopped) return;
      if (event.data instanceof ArrayBuffer) {
        // Bináris keretet csak a már igazolt motortól fogadunk el
        if (this.isVerified) this.onBinary?.(event.data);
        return;
      }
      if (typeof event.data !== "string") return;

      let parsed: ServerMessage;
      try {
        parsed = JSON.parse(event.data) as ServerMessage;
      } catch {
        return;
      }
      if (!parsed || typeof parsed.type !== "string") return;

      if (!this.isVerified && (parsed.type === "state" || parsed.type === "status" || parsed.type === "spectrum")) {
        this.isVerified = true;
        this.verifiedPort = port;
        if (this.verifyTimer !== null) {
          clearTimeout(this.verifyTimer);
          this.verifyTimer = null;
        }
        this.onPhaseChange?.("connected", port);
      }

      if (parsed.type === "spectrum") {
        this.onSpectrum?.(parsed as SpectrumMessage);
        return;
      }
      this.onMessage?.(parsed);
    };

    sock.onerror = () => {
      // Az onclose kezeli az újracsatlakozást
    };

    sock.onclose = () => {
      if (this.ws !== sock) return;
      this.ws = null;
      const wasVerified = this.isVerified;
      this.isVerified = false;
      if (this.verifyTimer !== null) {
        clearTimeout(this.verifyTimer);
        this.verifyTimer = null;
      }
      if (!this.stopped) {
        this.onPhaseChange?.("disconnected", null);
        this.scheduleNext(wasVerified);
      }
    };
  }

  private scheduleNext(wasVerified: boolean): void {
    if (this.stopped) return;
    let wrappedCycle = false;
    if (!wasVerified) {
      this.verifiedPort = null;
      const nextIndex = (this.portIndex + 1) % this.ports.length;
      wrappedCycle = nextIndex === 0;
      this.portIndex = nextIndex;
    }
    const delay = wasVerified
      ? RECONNECT_VERIFIED_MS
      : wrappedCycle
        ? RECONNECT_CYCLE_MS
        : RECONNECT_SCAN_MS;
    this.reconnectTimer = setTimeout(() => {
      this.reconnectTimer = null;
      this.connectCurrent();
    }, delay);
  }
}
