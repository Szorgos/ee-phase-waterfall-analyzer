import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage, ServerMessage } from "@/ws/protocol";

const sentMessages: ClientMessage[] = [];

vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: ClientMessage) => {
    sentMessages.push(msg);
    return true;
  },
}));

import { SKIP_CONFIRM_MS, SKIP_HOLD_MS, usePlayerStore } from "@/store/playerStore";

/** A motor „status” üzenete egy médiaállapottal (a valódi ingestServerMessage-en át). */
function status(media: Record<string, unknown>) {
  usePlayerStore.getState().ingestServerMessage({ type: "status", media } as unknown as ServerMessage);
}

const title = () => usePlayerStore.getState().media.title;
const artRequested = (id: string) =>
  sentMessages.some((m) => m.type === "get_media_art" && (m as { id?: string }).id === id);

const SONG_A = { available: true, app: "Brave", title: "Dal A", artist: "Előadó A", playing: true, art: "artA" };
const OTHER_TAB = { available: true, app: "Brave", title: "Másik lap", artist: "Csatorna", playing: false, art: "artX" };
const SONG_B = { available: true, app: "Brave", title: "Dal B", artist: "Előadó B", playing: true, art: "artB" };

describe("léptetés utáni tartás (külső lejátszó)", () => {
  beforeEach(() => {
    vi.useFakeTimers();
    vi.setSystemTime(new Date("2026-12-07T12:00:00Z"));
    sentMessages.length = 0;
    usePlayerStore.setState({ skipHoldUntil: 0, mediaSwitchPos: null, playHoldUntil: 0, mediaArtUrl: null });
    status(SONG_A);
  });
  afterEach(() => vi.useRealTimers());

  it("a ⏭ után a szünetelő másik lap nem jelenik meg; az új dal megerősítés után igen", () => {
    usePlayerStore.getState().mediaAction("next");
    expect(sentMessages.at(-1)).toEqual({ type: "media", action: "next" });

    status(OTHER_TAB);
    expect(title()).toBe("Dal A");
    expect(usePlayerStore.getState().media.artId).toBe("artA");
    expect(artRequested("artX")).toBe(false);

    status(SONG_B); // először csak jelölt
    expect(title()).toBe("Dal A");
    vi.advanceTimersByTime(SKIP_CONFIRM_MS);
    status(SONG_B); // változatlanul szól: megjelenik
    expect(title()).toBe("Dal B");
    expect(usePlayerStore.getState().media.artId).toBe("artB");
    expect(usePlayerStore.getState().skipHoldUntil).toBe(0);
  });

  it("a „szól” jelzéssel bevillanó másik lap sem jelenik meg", () => {
    usePlayerStore.getState().mediaAction("next");
    status({ ...OTHER_TAB, playing: true }); // a forrás a régi „szól” állapottal adja a másik lapot
    vi.advanceTimersByTime(800);
    status(SONG_B); // új jelölt: a másik lap nem erősödött meg
    expect(title()).toBe("Dal A");
    expect(artRequested("artX")).toBe(false);
    vi.advanceTimersByTime(SKIP_CONFIRM_MS);
    status(SONG_B);
    expect(title()).toBe("Dal B");
  });

  it("a tartásban már szünetelőként látott dal később „szól” jelzéssel sem jelenik meg", () => {
    usePlayerStore.getState().mediaAction("next");
    status(OTHER_TAB);
    status({ ...OTHER_TAB, playing: true });
    vi.advanceTimersByTime(SKIP_CONFIRM_MS);
    status({ ...OTHER_TAB, playing: true });
    expect(title()).toBe("Dal A");
    expect(artRequested("artX")).toBe(false);
  });

  it("a tartás lejárta után a nem szóló állapot is megjelenik", () => {
    usePlayerStore.getState().mediaAction("previous");
    vi.advanceTimersByTime(SKIP_HOLD_MS + 1);
    status(OTHER_TAB);
    expect(title()).toBe("Másik lap");
  });

  it("ugyanannak a dalnak a szünet állapota a tartás alatt is átmegy", () => {
    usePlayerStore.getState().mediaAction("next");
    status({ ...SONG_A, playing: false });
    expect(title()).toBe("Dal A");
    expect(usePlayerStore.getState().media.playing).toBe(false);
  });

  it("szüneteltetett állapotból léptetve nincs tartás", () => {
    status({ ...SONG_A, playing: false });
    usePlayerStore.getState().mediaAction("next");
    expect(usePlayerStore.getState().skipHoldUntil).toBe(0);
    status(OTHER_TAB);
    expect(title()).toBe("Másik lap");
  });

  it("léptetés közben a csúszka áll, az új dal megjelenésekor újraindul", () => {
    status({ ...SONG_A, position: 30, duration: 200 });
    vi.advanceTimersByTime(2000);
    usePlayerStore.getState().mediaAction("next");
    expect(usePlayerStore.getState().mediaSwitchPos).toBeCloseTo(32, 1);

    // a régi dal még „szól” jelzéssel jön (tovább számolt pozícióval): a csúszka ettől nem indul újra
    vi.advanceTimersByTime(800);
    status({ ...SONG_A, position: 33, duration: 200 });
    expect(usePlayerStore.getState().mediaSwitchPos).toBeCloseTo(32, 1);
    status(OTHER_TAB);
    expect(usePlayerStore.getState().mediaSwitchPos).toBeCloseTo(32, 1);

    status({ ...SONG_B, position: 0.5, duration: 180 });
    vi.advanceTimersByTime(SKIP_CONFIRM_MS);
    status({ ...SONG_B, position: 1.4, duration: 180 });
    expect(title()).toBe("Dal B");
    expect(usePlayerStore.getState().mediaSwitchPos).toBeNull();
    expect(usePlayerStore.getState().media.position).toBe(1.4);
  });

  it("ha a ⏮ ugyanazt a dalt indítja elölről, a csúszka azonnal újraindul", () => {
    status({ ...SONG_A, position: 30, duration: 200 });
    usePlayerStore.getState().mediaAction("previous");
    status({ ...SONG_A, position: 0.3, duration: 200 });
    expect(usePlayerStore.getState().mediaSwitchPos).toBeNull();
    expect(usePlayerStore.getState().skipHoldUntil).toBe(0);
    expect(usePlayerStore.getState().media.position).toBe(0.3);
  });

  it("a tartás lejártakor a csúszka is újraindul", () => {
    status({ ...SONG_A, position: 30, duration: 200 });
    usePlayerStore.getState().mediaAction("next");
    vi.advanceTimersByTime(SKIP_HOLD_MS + 1);
    status({ ...SONG_A, position: 38, duration: 200 });
    expect(usePlayerStore.getState().mediaSwitchPos).toBeNull();
  });

  it("a beépített lejátszónál nincs tartás", () => {
    status({ ...SONG_A, app: "Aqulify" });
    usePlayerStore.getState().mediaAction("next");
    expect(usePlayerStore.getState().skipHoldUntil).toBe(0);
  });
});
