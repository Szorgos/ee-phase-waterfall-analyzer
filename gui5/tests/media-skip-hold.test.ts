import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage, ServerMessage } from "@/ws/protocol";

const sentMessages: ClientMessage[] = [];

vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: ClientMessage) => {
    sentMessages.push(msg);
    return true;
  },
}));

import { SKIP_HOLD_MS, usePlayerStore } from "@/store/playerStore";

/** A motor „status” üzenete egy médiaállapottal (a valódi ingestServerMessage-en át). */
function status(media: Record<string, unknown>) {
  usePlayerStore.getState().ingestServerMessage({ type: "status", media } as unknown as ServerMessage);
}

const SONG_A = { available: true, app: "Brave", title: "Dal A", artist: "Előadó A", playing: true, art: "artA" };
const OTHER_TAB = { available: true, app: "Brave", title: "Másik lap", artist: "Csatorna", playing: false, art: "artX" };
const SONG_B = { available: true, app: "Brave", title: "Dal B", artist: "Előadó B", playing: true, art: "artB" };

describe("léptetés utáni tartás (külső lejátszó)", () => {
  beforeEach(() => {
    vi.useFakeTimers();
    vi.setSystemTime(new Date("2026-12-07T12:00:00Z"));
    sentMessages.length = 0;
    usePlayerStore.setState({ skipHoldUntil: 0, playHoldUntil: 0, mediaArtUrl: null });
    status(SONG_A);
  });
  afterEach(() => vi.useRealTimers());

  it("a ⏭ után a másik, szüneteltetett lap nem jelenik meg; az új dal igen", () => {
    usePlayerStore.getState().mediaAction("next");
    expect(sentMessages.at(-1)).toEqual({ type: "media", action: "next" });

    status(OTHER_TAB);
    let md = usePlayerStore.getState().media;
    expect(md.title).toBe("Dal A");
    expect(md.artId).toBe("artA");
    expect(sentMessages.some((m) => m.type === "get_media_art" && (m as { id?: string }).id === "artX")).toBe(false);

    status(SONG_B);
    md = usePlayerStore.getState().media;
    expect(md.title).toBe("Dal B");
    expect(md.artId).toBe("artB");
    expect(usePlayerStore.getState().skipHoldUntil).toBe(0);
  });

  it("a tartás lejárta után a nem szóló állapot is megjelenik", () => {
    usePlayerStore.getState().mediaAction("previous");
    vi.advanceTimersByTime(SKIP_HOLD_MS + 1);
    status(OTHER_TAB);
    expect(usePlayerStore.getState().media.title).toBe("Másik lap");
  });

  it("ugyanannak a dalnak a szünet állapota a tartás alatt is átmegy", () => {
    usePlayerStore.getState().mediaAction("next");
    status({ ...SONG_A, playing: false });
    const md = usePlayerStore.getState().media;
    expect(md.title).toBe("Dal A");
    expect(md.playing).toBe(false);
  });

  it("szüneteltetett állapotból léptetve nincs tartás", () => {
    status({ ...SONG_A, playing: false });
    usePlayerStore.getState().mediaAction("next");
    expect(usePlayerStore.getState().skipHoldUntil).toBe(0);
    status(OTHER_TAB);
    expect(usePlayerStore.getState().media.title).toBe("Másik lap");
  });

  it("a beépített lejátszónál nincs tartás", () => {
    status({ ...SONG_A, app: "Aqulify" });
    usePlayerStore.getState().mediaAction("next");
    expect(usePlayerStore.getState().skipHoldUntil).toBe(0);
  });
});
