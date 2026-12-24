// G4-2: a Zenetár állapotsora, a lapok darabszáma, az albumok a részletekkel, keresés és rács / lista váltó.
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";

const sent: Array<Record<string, unknown>> = [];
vi.mock("@/ws/session", async (orig) => ({
  ...(await orig<typeof import("@/ws/session")>()),
  sendEngineMessage: (m: Record<string, unknown>) => {
    sent.push(m);
    return true;
  },
}));

import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";
import { buildLibraryViewSlots } from "@/views/LibraryView";
import { loadI18nAndRo } from "./measureHarness";

const INITIAL = usePlayerStore.getState();
let container: HTMLDivElement;
let root: Root;
const q = (id: string) => container.querySelector(`[data-testid="${id}"]`) as HTMLElement | null;
const click = (el: HTMLElement | null) => {
  expect(el).not.toBeNull();
  act(() => void el!.dispatchEvent(new MouseEvent("click", { bubbles: true })));
};
const type = (el: HTMLInputElement, value: string) =>
  act(() => {
    Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, value);
    el.dispatchEvent(new Event("input", { bubbles: true }));
  });

// Kitalált albumok
const ALBUMS = [
  { id: "a1", title: "Hajnali vonat", artist: "Kitalált Trió", tracks: 2 },
  { id: "a2", title: "Kék óra", artist: "Minta Máté", tracks: 1 },
  { id: "a3", title: "Tetőkert", artist: "Kitalált Trió", tracks: 1 },
];

function render() {
  const slots = buildLibraryViewSlots();
  act(() =>
    root.render(
      <>
        {slots.toolbar}
        {slots.stage}
      </>
    )
  );
}

beforeAll(() => loadI18nAndRo());

beforeEach(() => {
  localStorage.clear();
  sent.length = 0;
  usePlayerStore.setState(INITIAL, true);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "library" });
  usePlayerStore.setState({
    libTab: "albums",
    albums: ALBUMS as never,
    albumsTotal: 7,
    libraryInfo: { ...INITIAL.libraryInfo, tracks: 40, albums: 7, roots: ["/zene/a", "/zene/b"] },
  });
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
});

describe("G4-2: Zenetár", () => {
  it("állapotsor: méret, mappák, bejárás egy helyen; a hiba szóval áll; a gomb a mappák ablakát nyitja", () => {
    render();
    expect(container.querySelectorAll('[data-testid="lib-status"]').length).toBe(1);
    expect(q("lib-status-size")!.textContent).toBe("40 szám · 7 album");
    expect(q("lib-status-roots")!.textContent).toBe("2 mappa · hibajelzés nélkül");
    expect(q("lib-status-scan")!.textContent).toBe("most nem fut");
    // A méret csak egyszer szerepel a nézetben
    expect(container.textContent!.split("40 szám · 7 album").length - 1).toBe(1);
    act(() =>
      usePlayerStore.setState({
        libraryInfo: { ...usePlayerStore.getState().libraryInfo, errorCount: 1, scanning: true, scanned: 12 },
      })
    );
    // A hibák száma gomb: a mappák ablakát nyitja
    expect(q("lib-status-roots")!.textContent).toBe("2 mappa · hibás:1");
    click(q("lib-status-roots")!.querySelector("button"));
    expect(useSystemStore.getState().activeModal).toBe("libraryRoots");
    act(() => useSystemStore.getState().closeModal());
    expect(q("lib-status-scan")!.textContent).toContain("(12)");
    click(q("btn-open-library-roots"));
    expect(useSystemStore.getState().activeModal).toBe("libraryRoots");
    // Kapcsolat nélkül a gomb le van tiltva
    act(() => useAppStore.setState({ connectionPhase: "disconnected" as never }));
    expect((q("btn-open-library-roots") as HTMLButtonElement).disabled).toBe(true);
  });

  it("darabszám a lapokon: csak ahol van mit számolni", () => {
    render();
    expect(q("lib-count-albums")!.textContent).toBe("7");
    expect(q("lib-count-lists")).toBeNull();
    expect(q("lib-count-queue")).toBeNull();
    expect(q("lib-count-folders")).toBeNull();
    act(() => usePlayerStore.setState({ queueCount: 3, playlists: [{ id: "p", name: "Minta" }] as never }));
    expect(q("lib-count-queue")!.textContent).toBe("3");
    expect(q("lib-count-lists")!.textContent).toBe("1");
  });

  it("keresés a betöltött albumok között, és őszinte felirat arról, mennyi van betöltve", () => {
    render();
    expect(q("lib-album-loaded")!.textContent).toBe("Betöltve: 3 / 7 album");
    const input = q("lib-album-search") as HTMLInputElement;
    expect(input.getAttribute("aria-label")).toBe("Keresés a betöltött albumok között");
    type(input, "trió");
    expect(q("album-card-a1")).not.toBeNull();
    expect(q("album-card-a3")).not.toBeNull();
    expect(q("album-card-a2")).toBeNull();
    type(input, "nincs ilyen");
    expect(q("lib-album-nomatch")!.textContent).toBe("Nincs találat a betöltött albumok között.");
    // A keresés nem küld üzenetet a motornak
    expect(sent.filter((m) => String(m.type).includes("search")).length).toBe(0);
    type(input, "");
    expect(q("album-card-a2")).not.toBeNull();
    // A továbbiak betöltése megmaradt
    expect(q("btn-albums-load-more")).not.toBeNull();
  });

  it("rács / lista váltó: ugyanazok az albumok és ugyanaz a megnyitás; a választás megmarad", () => {
    render();
    expect(q("btn-lib-view-grid")!.getAttribute("aria-pressed")).toBe("true");
    expect(q("albums-list")).toBeNull();
    click(q("btn-lib-view-list"));
    expect(q("albums-list")).not.toBeNull();
    expect(q("albums-list")!.querySelectorAll('[data-testid^="album-card-"]').length).toBe(3);
    expect(localStorage.getItem("aqulify_lib_album_view")).toBe("list");
    click(q("album-card-a2")!.querySelector("button"));
    expect(sent.some((m) => m.type === "library_album" && m.id === "a2")).toBe(true);
  });

  it("megnyitott album: a részletek és a rács együtt vannak a nézetben, a kiválasztott kártya jelölve; a Vissza bezárja", () => {
    render();
    act(() =>
      usePlayerStore.setState({
        currentAlbum: {
          id: "a1",
          title: "Hajnali vonat",
          artist: "Kitalált Trió",
          tracks: [
            { id: "t1", title: "Állomás", duration: 200 },
            { id: "t2", title: "Köd", duration: 180 },
          ],
        } as never,
      })
    );
    expect(q("album-detail-view")).not.toBeNull();
    expect(q("albums-grid-view")).not.toBeNull();
    expect(q("album-detail-view")!.parentElement!.getAttribute("data-open")).toBe("true");
    expect(q("album-card-a1")!.getAttribute("data-selected")).toBe("true");
    expect(q("album-card-a2")!.hasAttribute("data-selected")).toBe(false);
    click(q("btn-album-play"));
    expect(sent.some((m) => m.type === "queue_play" || m.type === "queue_play_source")).toBe(true);
    click(q("btn-album-back"));
    expect(q("album-detail-view")).toBeNull();
    expect(q("albums-grid-view")!.parentElement!.getAttribute("data-open")).toBe("false");
  });
});