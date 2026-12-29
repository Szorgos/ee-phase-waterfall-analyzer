import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import type { ServerMessage } from "@/ws/protocol";

vi.mock("@/ws/session", () => ({ sendEngineMessage: () => true }));

import { SEEK_HOLD_MS, usePlayerStore } from "@/store/playerStore";

const FILM = { available: true, app: "Aqulify", title: "Film", artist: "", playing: true, duration: 600, can: { seek: true } };
const status = (position: number, more: Record<string, unknown> = {}) =>
  usePlayerStore.getState().ingestServerMessage({ type: "status", media: { ...FILM, position, ...more } } as unknown as ServerMessage);
const pos = () => usePlayerStore.getState().media.position;

describe("tekerés: a csúszka a kért helyen marad", () => {
  beforeEach(() => {
    vi.useFakeTimers();
    vi.setSystemTime(new Date("2026-12-29T20:00:00Z"));
    usePlayerStore.setState({ skipHoldUntil: 0, mediaSwitchPos: null, playHoldUntil: 0, seekHold: null });
    status(100);
  });
  afterEach(() => vi.useRealTimers());

  it("a tekerés előtt indult jelentés nem rántja vissza; a megérkezés után megint a motor helye él", () => {
    usePlayerStore.getState().seekTo(300);
    vi.advanceTimersByTime(200);
    status(100.2); // még a régi hely
    expect(pos()).toBeCloseTo(300.2, 5);
    vi.advanceTimersByTime(200);
    status(300.1);
    expect(pos()).toBe(300.1);
    status(305); // visszaigazolás után nincs tartás
    expect(pos()).toBe(305);
  });

  it("szünetben a kért hely áll, és a tartás lejár, ha a motor máshová érkezett", () => {
    status(100, { playing: false });
    usePlayerStore.getState().seekTo(300);
    vi.advanceTimersByTime(500);
    status(100, { playing: false });
    expect(pos()).toBe(300);
    vi.advanceTimersByTime(SEEK_HOLD_MS);
    status(296, { playing: false }); // kulcskockára ugrott
    expect(pos()).toBe(296);
  });

  it("az előző gomb után ugyanaz a film elölről azonnal látszik", () => {
    usePlayerStore.getState().seekTo(300);
    usePlayerStore.getState().mediaAction("previous");
    status(0);
    expect(pos()).toBe(0);
  });

  it("másik tételnél nincs tartás", () => {
    usePlayerStore.getState().seekTo(300);
    vi.advanceTimersByTime(100);
    status(3, { title: "Másik film" });
    expect(pos()).toBe(3);
  });
});
