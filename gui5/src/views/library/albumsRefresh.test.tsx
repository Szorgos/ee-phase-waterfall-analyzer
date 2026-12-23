/**
 * albumsRefresh.test.tsx – az albumrács a zenetár változása (mappa hozzáadása, törlése, újraolvasás) után magától
 * frissül: a motor `library.rev` értéke jelzi a változást, folyamatos lekérdezés nincs.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";

vi.mock("@/ws/session", () => ({
  sendEngineMessage: vi.fn(),
  getWsSession: vi.fn().mockReturnValue(null),
}));

import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { AlbumsPane } from "@/views/library/AlbumsPane";
import type { ServerMessage } from "@/ws/protocol";
import { sendEngineMessage } from "@/ws/session";

(globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

let host: HTMLDivElement;
let root: Root;
const initial = usePlayerStore.getState();

const albums = (from: number, n: number) =>
  Array.from({ length: n }, (_, i) => ({ id: `a${from + i}`, title: `Album ${from + i}` }));

function ingest(msg: Record<string, unknown>) {
  act(() => usePlayerStore.getState().ingestServerMessage(msg as unknown as ServerMessage));
}
const status = (rev: number, scanning = false, n = 0) =>
  ingest({ type: "status", library: { rev, scanning, tracks: n, albums: n } });
const reply = (offset: number, total: number, n: number) =>
  ingest({ type: "library_albums", offset, total, items: albums(offset, n) });

function requests() {
  return vi
    .mocked(sendEngineMessage)
    .mock.calls.map(([m]) => m as { type: string; offset?: number; limit?: number })
    .filter((m) => m.type === "library_albums");
}
const cards = () => host.querySelectorAll('[data-testid^="album-card-"]').length;

describe("Albumrács: frissülés a zenetár változása után", () => {
  beforeEach(() => {
    usePlayerStore.setState(initial, true);
    useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
    vi.mocked(sendEngineMessage).mockClear();
    host = document.createElement("div");
    document.body.appendChild(host);
    root = createRoot(host);
    status(1, false, 1);
    act(() => root.render(<AlbumsPane />));
    reply(0, 1, 1);
    vi.mocked(sendEngineMessage).mockClear();
  });

  afterEach(() => {
    act(() => root.unmount());
    host.remove();
  });

  it("mappa hozzáadása: a bejárás végén egy kérés megy ki, és megjelennek az új albumok", () => {
    expect(cards()).toBe(1);
    // A mappák mentésének válasza már az új számot hozza, a bejárás még fut
    ingest({ type: "library", rev: 2, scanning: true, tracks: 0, albums: 0, roots: ["/zene"] });
    status(2, true);
    expect(requests()).toHaveLength(0);
    expect(cards()).toBe(1); // közben a régi rács marad, nem ürül ki

    status(3, false, 4);
    expect(requests()).toEqual([{ type: "library_albums", offset: 0, limit: 60 }]);
    reply(0, 4, 4);
    expect(cards()).toBe(4);
  });

  it("nem kérdez folyamatosan: változatlan rev mellett az állapotüzenetekre nincs új kérés", () => {
    status(2, false, 4);
    reply(0, 4, 4);
    for (let i = 0; i < 20; i++) status(2, false, 4);
    expect(requests()).toHaveLength(1);
  });

  it("mappa törlése: az eltűnt albumok a rácsból is eltűnnek", () => {
    status(2, false, 3);
    reply(0, 3, 3);
    expect(cards()).toBe(3);
    status(3, false, 0);
    reply(0, 0, 0);
    expect(cards()).toBe(0);
  });

  it("üres zenetárnál az első mappa albumai is megjelennek", () => {
    status(2, false, 0);
    reply(0, 0, 0);
    status(3, false, 2);
    reply(0, 2, 2);
    expect(cards()).toBe(2);
  });

  it("a már betöltött oldalak megmaradnak, a kártyák DOM-elemei nem cserélődnek (a görgetés nem ugrik)", () => {
    act(() => usePlayerStore.setState({ albums: albums(0, 120), albumsTotal: 700 }));
    const card = host.querySelector('[data-testid="album-card-a100"]');
    expect(card).not.toBeNull();
    status(2, false, 701);
    expect(requests()).toEqual([{ type: "library_albums", offset: 0, limit: 120 }]);
    expect(cards()).toBe(120);
    reply(0, 701, 120);
    expect(cards()).toBe(120);
    expect(host.querySelector('[data-testid="album-card-a100"]')).toBe(card);
  });

  it("500-nál több betöltött albumnál részletekben kér (a motor korlátja), és egyszerre cserél", () => {
    act(() => usePlayerStore.setState({ albums: albums(0, 540), albumsTotal: 700 }));
    status(2, false, 700);
    reply(0, 700, 500);
    expect(cards()).toBe(540);
    expect(requests()).toEqual([
      { type: "library_albums", offset: 0, limit: 500 },
      { type: "library_albums", offset: 500, limit: 40 },
    ]);
    reply(500, 700, 40);
    expect(cards()).toBe(540);
    expect(usePlayerStore.getState().albumsLoading).toBe(false);
  }, 20_000);   // 540 kártyát rajzol jsdom-ban: terhelt gépen az alap 5 s kevés

  it("a megnyitott albumot a frissítés nem zárja be", () => {
    ingest({ type: "library_album", id: "a0", title: "Album 0", tracks: [] });
    status(2, false, 2);
    reply(0, 2, 2);
    expect(host.querySelector('[data-testid="album-detail-view"]')).not.toBeNull();
    act(() => usePlayerStore.getState().closeAlbum());
    expect(cards()).toBe(2);
  });

  it("másik nézetben nem kér; visszatéréskor egyszer frissít", () => {
    act(() => root.render(<div />));
    status(2, false, 2);
    expect(requests()).toHaveLength(0);
    act(() => root.render(<AlbumsPane />));
    expect(requests()).toHaveLength(1);
    reply(0, 2, 2);
    expect(cards()).toBe(2);
  });

  it("megszakadt kérés után, újracsatlakozáskor újra kér", () => {
    status(2, false, 2);
    act(() => {
      useAppStore.setState({ connectionPhase: "disconnected" as never });
      usePlayerStore.getState().markAlbumsStale();
    });
    expect(requests()).toHaveLength(1);
    act(() => useAppStore.setState({ connectionPhase: "connected" }));
    expect(requests()).toHaveLength(2);
    reply(0, 2, 2);
    expect(cards()).toBe(2);
  });
});