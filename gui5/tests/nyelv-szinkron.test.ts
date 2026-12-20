// Nyelvszinkron a motor felé (2026-12-20): ha a motor `state` üzenetében nincs `language` (még nincs `language.txt`), a
// felület elküldi a saját nyelvét a meglévő `set_language` üzenettel, kapcsolatonként egyszer. Nem üres motornyelvnél nem
// küld semmit. A teszt a valódi `startEngineSession` összekötést használja; csak a WebSocket-kliens hamis.
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { useAppStore } from "@/store/appStore";
import type { ClientMessage, ServerMessage } from "@/ws/protocol";

interface FakeOpts {
  onPhaseChange: (phase: string, port: number | null) => void;
  onMessage: (msg: ServerMessage) => void;
}
const h = vi.hoisted(() => ({ opts: null as unknown, sent: [] as unknown[] }));

vi.mock("@/ws/client", () => ({
  AqulifyWsClient: class {
    constructor(opts: unknown) {
      h.opts = opts;
    }
    start() {}
    stop() {}
    send(m: unknown) {
      h.sent.push(m);
      return true;
    }
    sendBinary() {
      return true;
    }
    setTarget() {}
    reconnectNow() {}
  },
}));

import { startEngineSession } from "@/ws/session";

const opts = () => h.opts as FakeOpts;
const setLang = () => h.sent.filter((m) => (m as ClientMessage).type === "set_language") as Array<{ val: string }>;
const state = (extra: Record<string, unknown> = {}) => ({ type: "state", ...extra }) as unknown as ServerMessage;

let stop: () => void;

beforeEach(() => {
  h.sent.length = 0;
  localStorage.clear();
  useAppStore.setState({ lang: "hu" });
  stop = startEngineSession();
});

afterEach(() => {
  stop();
  vi.restoreAllMocks();
});

describe("nyelvszinkron: üres motornyelvnél a felület elküldi a sajátját", () => {
  it("state `language` nélkül → egyetlen set_language a felület nyelvével", () => {
    opts().onMessage(state({ sample_rate: 48000 }));
    expect(setLang()).toEqual([{ type: "set_language", val: "hu" }]);
  });

  it("üres szöveges `language` is üresnek számít", () => {
    useAppStore.setState({ lang: "en" });
    opts().onMessage(state({ language: "" }));
    expect(setLang()).toEqual([{ type: "set_language", val: "en" }]);
  });

  it("nincs ismételt küldés: sem a következő state-ekre, sem arra, ha a motor már visszaadja a nyelvet", () => {
    opts().onMessage(state());
    opts().onMessage(state());
    opts().onMessage(state({ language: "hu" }));
    opts().onMessage(state());
    expect(setLang()).toHaveLength(1);
  });

  it("ha a motor már küld nyelvet (akár eltérőt), a felület nem küld semmit", () => {
    opts().onMessage(state({ language: "en" }));
    opts().onMessage(state({ language: "hu" }));
    expect(setLang()).toEqual([]);
    expect(useAppStore.getState().lang).toBe("hu");
  });

  it("nem state üzenetre nem küld", () => {
    opts().onMessage({ type: "status" } as unknown as ServerMessage);
    expect(setLang()).toEqual([]);
  });

  it("a kapcsolat megszakadása után (új motor) újra egyszer küldhet", () => {
    opts().onMessage(state());
    opts().onPhaseChange("disconnected", null);
    opts().onMessage(state());
    expect(setLang()).toHaveLength(2);
  });
});
