// A Zenetár az elfogadott terv szerint (asztal-A-zenetar-5): a felső sor eszközei, a halk állapotsor, a borító nélküli
// album jele, és a megnyitott album kártyája (telt Lejátszás, mellette A sor végére, alattuk halkan a többi).
// A régebbi tulajdonságokat (darabszámok, keresés, rács / lista, megnyitás) a zenetar-g4-2.test.tsx őrzi.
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
import { buildLibraryViewSlots } from "@/views/LibraryView";
import { albumMonogram } from "@/views/library/AlbumsPane";
import { loadI18nAndRo } from "./measureHarness";

const INITIAL = usePlayerStore.getState();
let container: HTMLDivElement;
let root: Root;
const q = (id: string) => container.querySelector(`[data-testid="${id}"]`) as HTMLElement | null;
const click = (el: Element | null) => {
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
  { id: "a1", title: "Tizenegy lépés", artist: "Kitalált Trió", art: true },
  { id: "a2", title: "Kőhíd", artist: "Minta Máté" },
];
const DETAIL = {
  id: "a1",
  title: "Tizenegy lépés",
  artist: "Kitalált Trió",
  year: 2024,
  tracks: [
    { id: "t1", title: "Hajnali vonat", artist: "Kitalált Trió", duration: 307 },
    { id: "t2", title: "Üveghegy", artist: "Vendég Vera", duration: 252 },
  ],
};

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
    albumsTotal: 2,
    artCache: { a1: "data:image/png;base64,AAAA" },
    libraryInfo: { ...INITIAL.libraryInfo, tracks: 9, albums: 2, roots: ["/zene"] },
  });
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
});

describe("Zenetár az elfogadott terv szerint", () => {
  it("a borító nélküli album jele a cím kezdőbetűiből áll", () => {
    expect(albumMonogram("Tizenegy lépés")).toBe("TL");
    expect(albumMonogram("Óra és inga")).toBe("ÓÉ");
    expect(albumMonogram("Kőhíd")).toBe("KŐ");
    expect(albumMonogram("  ")).toBe("");
    render();
    // akinek van borítója, annál a kép áll; akinek nincs, annál a betűjel (a képernyőolvasónak egyik sem szól)
    expect(q("album-card-a1")!.querySelector("img")!.getAttribute("alt")).toBe("");
    expect(q("album-card-a1")!.querySelector(".aq-zt-monogram")).toBeNull();
    const jel = q("album-card-a2")!.querySelector(".aq-zt-monogram")!;
    expect(jel.getAttribute("data-jel")).toBe("KŐ");
    expect(jel.getAttribute("aria-hidden")).toBe("true");
    // a betűjel nem része a gomb szövegének (és így az elérhető nevének sem)
    expect(q("album-card-a2")!.querySelector("button")!.textContent).toBe("KőhídMinta Máté");
    expect(q("album-card-a2")!.querySelector("img")).toBeNull();
  });

  it("felső sor: a kereső és a rács / lista váltó csak az Albumoknál áll; a Zenei mappák gomb és a súgó mindig", () => {
    render();
    expect(q("lib-album-search")).not.toBeNull();
    expect(q("btn-lib-view-grid")).not.toBeNull();
    expect(q("btn-open-library-roots")).not.toBeNull();
    expect(q("help-link-library.albums")).not.toBeNull();
    act(() => usePlayerStore.getState().setLibTab("queue"));
    expect(q("lib-album-search")).toBeNull();
    expect(q("btn-lib-view-grid")).toBeNull();
    expect(q("btn-open-library-roots")).not.toBeNull();
    expect(q("help-link-library.queue")).not.toBeNull();
  });

  it("a keresett szöveg az alnézet újranyitásakor üres, a lista állás megmarad", () => {
    render();
    type(q("lib-album-search") as HTMLInputElement, "kőhíd");
    expect(q("album-card-a1")).toBeNull();
    click(q("btn-lib-view-list"));
    act(() => usePlayerStore.getState().setLibTab("folders"));
    act(() => usePlayerStore.getState().setLibTab("albums"));
    expect((q("lib-album-search") as HTMLInputElement).value).toBe("");
    expect(q("album-card-a1")).not.toBeNull();
    expect(q("albums-list")).not.toBeNull();
    expect(q("btn-lib-view-list")!.getAttribute("aria-pressed")).toBe("true");
  });

  it("állapotsor: amíg nem fut bejárás, az a rész csak a képernyőolvasónak szól; futás közben látszik", () => {
    render();
    const resz = () => q("lib-status-scan")!.parentElement!;
    expect(resz().classList.contains("sr-only")).toBe(true);
    expect(q("lib-status-roots")!.parentElement!.getAttribute("data-state")).toBe("ok");
    act(() =>
      usePlayerStore.setState({
        libraryInfo: { ...usePlayerStore.getState().libraryInfo, scanning: true, scanned: 3, errorCount: 1 },
      })
    );
    expect(resz().classList.contains("sr-only")).toBe(false);
    expect(q("lib-status-roots")!.parentElement!.getAttribute("data-state")).toBe("error");
    // a három adat neve a képernyőolvasónak megmarad
    expect(q("lib-status")!.textContent).toContain("Zene- és filmmappák: ");
    expect(q("lib-status")!.textContent).toContain("Bejárás: ");
  });

  it("megnyitott album: telt Lejátszás, mellette A sor végére, alattuk halkan a többi; az előadó csak ott áll, ahol más", () => {
    render();
    act(() => usePlayerStore.setState({ currentAlbum: DETAIL as never }));
    const kartya = q("album-detail-view")!;
    expect(kartya.querySelector("h2")!.textContent).toBe("Tizenegy lépés");
    const gomb = (felirat: string) =>
      Array.from(kartya.querySelectorAll("button")).find((b) => b.textContent?.trim() === felirat) ?? null;
    expect(q("btn-album-play")!.textContent).toBe("Lejátszás");
    expect(q("btn-album-play")!.getAttribute("title")).toBe("Album lejátszása");
    for (const f of ["A sor végére", "Keverve", "Következőként"]) expect(gomb(f), f).not.toBeNull();
    // szerkeszthető lista nélkül is ott van: a menüjében új lista készíthető (rajz: filmek-listak-580)
    expect(gomb("Listához adás...")).not.toBeNull();
    // a kártyán egy telt gomb van
    expect(kartya.querySelectorAll(".aq-btn-primary").length).toBe(1);
    // a számok darabszáma egyszer szerepel
    expect(kartya.textContent!.split("2 szám").length - 1).toBe(1);

    click(gomb("A sor végére"));
    expect(sent.find((m) => m.type === "queue_add")).toMatchObject({ next: false, source: "album", id: "a1" });
    sent.length = 0;
    click(gomb("Következőként"));
    expect(sent.find((m) => m.type === "queue_add")).toMatchObject({ next: true, source: "album", id: "a1" });
    act(() => usePlayerStore.setState({ playlists: [{ id: "p1", name: "Minta" }] as never }));
    expect(gomb("Listához adás...")).not.toBeNull();

    sent.length = 0;
    click(q("btn-album-play"));
    expect(sent.find((m) => m.type === "queue_play")).toMatchObject({ source: "album", id: "a1" });

    // számsorok: sorszám, cím, hossz; kattintásra onnan indul
    const sorok = Array.from(kartya.querySelectorAll(".aq-zt-szam"));
    expect(sorok.length).toBe(2);
    expect(sorok[0]!.querySelector("small")).toBeNull();
    expect(sorok[1]!.querySelector("small")!.textContent).toBe("Vendég Vera");
    sent.length = 0;
    click(sorok[1]!.querySelector("button"));
    expect(sent.find((m) => m.type === "queue_play")).toMatchObject({ source: "album", id: "a1", start: "t2" });
  });
});
