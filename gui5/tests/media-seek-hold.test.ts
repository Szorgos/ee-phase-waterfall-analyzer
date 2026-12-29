import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import type { ServerMessage } from "@/ws/protocol";

vi.mock("@/ws/session", () => ({ sendEngineMessage: () => true }));

import { SEEK_HOLD_MS, SEEK_LAND_MS, usePlayerStore } from "@/store/playerStore";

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

  describe("film", () => {
    const film = (position: number, more: Record<string, unknown> = {}) => status(position, { kind: "video", ...more });
    /** Amit a csúszka mutat: a hely, az időbélyegtől továbbszámolva. */
    const shown = () => {
      const m = usePlayerStore.getState().media;
      return m.position + (m.playing ? Math.max(0, Date.now() - m.positionAtMs) / 1000 : 0);
    };

    it("a megérkezésig a kért helyen áll, nem szalad előre és nem lép vissza", () => {
      film(100);
      usePlayerStore.getState().seekTo(300);
      film(100.4); // a tekerés előtt indult jelentés
      for (let i = 0; i < 5; ++i) {
        vi.advanceTimersByTime(499);
        expect(shown()).toBe(300);
        film(300); // a motor: a tekerés még úton van
        expect(shown()).toBe(300);
      }
      film(300.25);
      expect(shown()).toBe(300.25);
      vi.advanceTimersByTime(400);
      expect(shown()).toBeCloseTo(300.65, 5);
    });

    it("a kulcskockára érkezett tekerés helye azonnal látszik, a beragadt tekerés pedig nem tartja örökké", () => {
      film(100);
      usePlayerStore.getState().seekTo(300);
      film(300);
      film(296); // a motor már visszaigazolta a tekerést: ez a valódi hely
      expect(shown()).toBe(296);
      usePlayerStore.getState().seekTo(400);
      vi.advanceTimersByTime(SEEK_LAND_MS);
      film(400);
      vi.advanceTimersByTime(300);
      expect(shown()).toBeCloseTo(400.3, 5);
    });
  });

  it("másik tételnél nincs tartás", () => {
    usePlayerStore.getState().seekTo(300);
    vi.advanceTimersByTime(100);
    status(3, { title: "Másik film" });
    expect(pos()).toBe(3);
  });
});
