// A Zenetár közös menüje (a „…” gomb, a jobb gomb és a menü billentyű) és a több elem kijelölése (elfogadott rajz:
// filmek-listak-580, 2026-12-30). Régi motorral a mai üzenetek mennek ki, „playlist_edit” képességgel egy közös üzenet.
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";

const sent: Array<Record<string, unknown>> = [];

import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { clearSelection, newSources, PLAYLIST_EDIT_CAP, oldSources, useLibrarySelection } from "@/store/libraryTargets";
import { usePlayerStore, type LibrarySubTab } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";
import { buildLibraryViewSlots } from "@/views/LibraryView";
import * as session from "@/ws/session";
import { loadI18nAndRo } from "./measureHarness";

const INITIAL = usePlayerStore.getState();
let host: HTMLDivElement;
let root: Root;
const all = (s: string, scope: ParentNode = document) => [...scope.querySelectorAll<HTMLElement>(s)];
const menu = () => document.querySelector<HTMLElement>('[data-testid="context-menu"]');
const items = () => all('[role="menuitem"]').map((m) => m.querySelector(".truncate")!.textContent);
const item = (label: string) => all('[role="menuitem"]').find((m) => m.querySelector(".truncate")?.textContent === label)!;
const bar = () => document.querySelector<HTMLElement>('[data-testid="selection-bar"]');
const barButton = (label: string) => all("button", bar()!).find((b) => b.textContent === label)!;
const toasts = () => useSystemStore.getState().toasts.map((x) => x.text);
const settle = () => act(async () => { await new Promise((r) => setTimeout(r, 30)); });
const click = async (el: Element, init: MouseEventInit = {}) => {
  expect(el).toBeTruthy();
  act(() => { el.dispatchEvent(new MouseEvent("click", { bubbles: true, cancelable: true, detail: 1, ...init })); });
  await settle();
};
const rightClick = async (el: Element) => {
  const e = new MouseEvent("contextmenu", { bubbles: true, cancelable: true, button: 2, clientX: 40, clientY: 50 });
  act(() => { el.dispatchEvent(e); });
  await settle();
  return e;
};
const caps = (...c: string[]) => useDspStore.setState({ caps: c });
const engine = (m: Record<string, unknown>) => act(() => usePlayerStore.getState().ingestServerMessage(m as never));

const FOLDER = {
  id: "f1", name: "Gyűjtemény",
  folders: [
    { id: "a", name: "Jazz", tracks: 128, videos: 0 }, { id: "b", name: "Kamara", tracks: 212, videos: 0 },
    { id: "c", name: "Esti filmek", tracks: 0, videos: 7 }, { id: "d", name: "Gyerekdalok", tracks: 46, videos: 0 }],
  tracks: [{ id: "t1", title: "Üveghegy" }, { id: "t2", title: "Sós szél" }],
  videos: [{ id: "v_1", title: "Hajnali kompok", duration: 0, position: 0 }, { id: "v_2", title: "Hídépítők", duration: 0, position: 0 }],
};
const LISTS = [{ id: "p1", name: "Péntek este", count: 12 }, { id: "p2", name: "Okos", smart: true, count: 5 }, { id: "p3", name: "Vezetéshez", count: 48 }];

function render(tab: LibrarySubTab, player: object = {}) {
  usePlayerStore.setState({ libTab: tab, playlists: LISTS, ...player } as never);
  const s = buildLibraryViewSlots();
  act(() => root.render(<>{s.toolbar}{s.stage}</>));
  sent.length = 0;
}
const folders = () => render("folders", { currentFolder: FOLDER, folderTrail: [{ id: "f1", name: "Gyűjtemény" }] });
const tile = (i: number) => all(".aq-zt-mcsempe")[i]!;

beforeAll(() => loadI18nAndRo());
beforeEach(() => {
  localStorage.clear();
  vi.spyOn(session, "sendEngineMessage").mockImplementation((m) => { sent.push(m as unknown as Record<string, unknown>); return true; });
  usePlayerStore.setState(INITIAL, true);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "library" });
  useSystemStore.setState({ toasts: [] });
  caps();
  host = document.body.appendChild(document.createElement("div"));
  root = createRoot(host);
});
afterEach(async () => {
  clearSelection();
  act(() => root.unmount());
  await settle();
  host.remove();
  vi.restoreAllMocks();
});

describe("a mappa menüje", () => {
  it("jobb gombra a mutató helyén nyílik, a böngésző saját menüje nélkül; ugyanazok a pontok, mint a „…” gombon", async () => {
    folders();
    const e = await rightClick(tile(0).querySelector("button")!);
    expect(e.defaultPrevented).toBe(true);
    const context = items();
    expect(context).toEqual(["Lejátszás", "Keverve", "Következőként", "A sor végére", "Listához adás", "Kijelölés"]);
    await click(item("Keverve"));
    expect(sent).toEqual([{ type: "queue_shuffle", on: true }, { type: "queue_play", source: "folder", id: "a" }]);
    expect(menu()).toBeNull();
    await click(tile(0).querySelector('[aria-haspopup="menu"]')!);
    expect(items()).toEqual(context);
  });

  it("a menü billentyűre és Shift+F10-re is megnyílik; bezárás után a fókusz a mappán marad", async () => {
    folders();
    const button = tile(1).querySelector<HTMLElement>(".aq-zt-mcsempe-fo")!;
    for (const init of [{ key: "ContextMenu" }, { key: "F10", shiftKey: true }]) {
      act(() => button.focus());
      act(() => { button.dispatchEvent(new KeyboardEvent("keydown", { bubbles: true, cancelable: true, ...init })); });
      await settle();
      expect(menu()).not.toBeNull();
      act(() => { document.activeElement!.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape", bubbles: true, cancelable: true })); });
      await settle();
      expect(menu()).toBeNull();
      expect(document.activeElement).toBe(button);
    }
  });

  it("csak filmes mappa: régi motorral le van tiltva, indokkal; új motorral indul", async () => {
    folders();
    await rightClick(tile(2));
    expect(item("Lejátszás").getAttribute("aria-disabled")).toBe("true");
    expect(item("Lejátszás").getAttribute("title")).toContain("frissebb Aqulify");
    act(() => caps(PLAYLIST_EDIT_CAP));
    await rightClick(tile(2));
    await click(item("Lejátszás"));
    expect(sent.at(-1)).toEqual({ type: "queue_play", sources: [{ source: "folder", id: "c", deep: true, films: true }] });
  });

  it("film: Lejátszás és sorba tétel a jobb gombbal, a kattintott filmre", async () => {
    folders();
    await rightClick(all('[data-testid="folder-film"]')[1]!);
    await click(item("A sor végére"));
    expect(sent).toEqual([{ type: "queue_add", next: false, source: "videos", ids: ["v_2"] }]);
  });
});

describe("hozzáadás listához", () => {
  const openLists = async (el: Element) => { await rightClick(el); await click(item("Listához adás")); };

  it("az új lista és a saját listák választhatók, az okos lista nem; a „Hozzáadva” csak a motor válasza után jelenik meg", async () => {
    folders();
    await openLists(all(".aq-zt-szam")[0]!);
    expect(items().slice(-3)).toEqual(["Új lista…", "Péntek este", "Vezetéshez"]);
    await click(item("Vezetéshez"));
    expect(sent).toEqual([{ type: "playlist_add", id: "p3", source: "tracks", ids: ["t1"] }]);
    expect(toasts()).toEqual([]);
    engine({ type: "playlist", id: "p3", name: "Vezetéshez", items: [] });
    expect(toasts()).toEqual(["Hozzáadva: Vezetéshez"]);
    // a válasz nem nyitja meg a listát a Listák fülön
    expect(usePlayerStore.getState().currentPlaylist).toBeNull();
  });

  it("ha a motor elutasítja, azt írja ki, és nem mondja, hogy hozzáadta", async () => {
    folders();
    await openLists(all(".aq-zt-szam")[0]!);
    await click(item("Péntek este"));
    engine({ type: "playlist_result", ok: false, error: "empty" });
    expect(toasts()).toEqual(["Nem sikerült hozzáadni ehhez: Péntek este"]);
  });

  it("mappa meglévő listához: régi motorral letiltva, új motorral közös forrással; új lista mappából a réginél is van", async () => {
    folders();
    await openLists(tile(0));
    expect(item("Péntek este").getAttribute("aria-disabled")).toBe("true");
    await click(item("Új lista…"));
    const input = document.querySelector<HTMLInputElement>('[role="dialog"] input')!;
    act(() => {
      Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(input, "Esti jazz");
      input.dispatchEvent(new Event("input", { bubbles: true }));
    });
    await click(all('[role="dialog"] button').find((b) => b.textContent === "Mentés")!);
    expect(sent).toEqual([{ type: "playlist_create", name: "Esti jazz", source: "folder", id: "a" }]);
    sent.length = 0;
    act(() => caps(PLAYLIST_EDIT_CAP));
    await openLists(tile(0));
    await click(item("Péntek este"));
    expect(sent).toEqual([{ type: "playlist_add", id: "p1", sources: [{ source: "folder", id: "a", deep: true, films: true }], brief: true }]);
    // a rövid válaszból visszajelzés lesz, visszavonással
    sent.length = 0;
    engine({ type: "playlist_result", ok: true, id: "p1", name: "Péntek este", count: 140, undo: { step: 7, op: "add", count: 128 } });
    expect(toasts()).toEqual(["Hozzáadva: Péntek este"]);
    act(() => useSystemStore.getState().toasts[0]!.action!.onClick());
    expect(sent).toEqual([{ type: "playlist_list" }, { type: "playlist_undo", id: "p1", step: 7, brief: true }]);
    // ha a visszavonás már nem megy, azt kiírja (a lista nincs megnyitva, ezért nincs mit újrakérni)
    engine({ type: "playlist_result", ok: false, error: "changed" });
    expect(toasts().at(-1)).toContain("visszavonás nem sikerült");
    expect(sent).toHaveLength(2);
  });
});

describe("kijelölés", () => {
  const keys = () => [...useLibrarySelection.getState().keys];
  const fo = (i: number) => tile(i).querySelector(".aq-zt-mcsempe-fo")!;

  it("Ctrl egyenként, Shift tartományt; kijelölés közben a sima kattintás is jelöl, a mappa nem nyílik meg", async () => {
    folders();
    await click(fo(0), { ctrlKey: true });
    await click(fo(2), { shiftKey: true });
    expect(keys()).toEqual(["folder:a", "folder:b", "folder:c"]);
    await click(fo(1));
    expect(keys()).toEqual(["folder:a", "folder:c"]);
    expect(sent).toEqual([]);
    expect(bar()!.textContent).toContain("2 kijelölve");
    expect(bar()!.textContent).toContain("128 szám · 7 film");
    expect(tile(0).querySelector('[role="checkbox"]')!.getAttribute("aria-checked")).toBe("true");
    act(() => { window.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape" })); });
    expect(bar()).toBeNull();
    await click(fo(1));
    expect(sent).toContainEqual(expect.objectContaining({ type: "library_folder", id: "b" }));
  });

  it("a mappa kártyáján a „Kijelölés” gomb üresen indít: a sáv gombjai tiltva, a sima kattintás jelöl", async () => {
    folders();
    expect(document.querySelector('[data-testid="folder-counts"]')!.textContent).toBe("4 mappa · 388 szám · 9 film");
    const gomb = all(".aq-zt-masodik button").find((b) => b.textContent === "Kijelölés")!;
    await click(gomb);
    expect(bar()!.textContent).toContain("0 kijelölve");
    await click(barButton("Lejátszás"));
    expect(sent).toEqual([]);
    await click(fo(1));
    expect(keys()).toEqual(["folder:b"]);
    await click(gomb);
    expect(bar()).toBeNull();
  });

  it("Lejátszás a képernyő sorrendjében, nem a kattintáséban; utána a kijelölés megszűnik", async () => {
    folders();
    await click(tile(3).querySelector('[role="checkbox"]')!);
    await click(tile(0).querySelector('[role="checkbox"]')!);
    await click(all(".aq-zt-szam-fo")[1]!);
    await click(barButton("Lejátszás"));
    expect(sent).toEqual([
      { type: "queue_shuffle", on: false },
      { type: "queue_play", source: "folder", id: "a" },
      { type: "queue_add", next: false, source: "folder", id: "d" },
      { type: "queue_add", next: false, source: "tracks", ids: ["t2"] }]);
    expect(bar()).toBeNull();
  });

  it("új motorral a kijelölés egyetlen üzenet; több mappa egyszerre adható listához", async () => {
    caps(PLAYLIST_EDIT_CAP);
    folders();
    await click(fo(0), { ctrlKey: true });
    await click(fo(2), { ctrlKey: true });
    await click(barButton("Listához adás"));
    await click(item("Vezetéshez"));
    expect(sent).toEqual([{ type: "playlist_add", id: "p3", sources: [{ source: "folder", ids: ["a", "c"], deep: true, films: true }], brief: true }]);
    expect(bar()).toBeNull();
  });

  it("jobb gomb egy kijelölt elemen az összes kijelöltre hat, kijelöletlenen csak arra az egyre", async () => {
    folders();
    await click(fo(0), { ctrlKey: true });
    await click(fo(1), { ctrlKey: true });
    await rightClick(tile(1));
    await click(item("A sor végére"));
    expect(sent.map((m) => m.id)).toEqual(["a", "b"]);
    sent.length = 0;
    await rightClick(tile(3));
    await click(item("A sor végére"));
    expect(sent.map((m) => m.id)).toEqual(["d"]);
  });

  it("másik mappába lépve megszűnik; ami közben eltűnt a mappából, az nem marad kijelölve", async () => {
    folders();
    await click(fo(0), { ctrlKey: true });
    await click(fo(1), { ctrlKey: true });
    engine({ type: "library_folder", ...FOLDER, folders: FOLDER.folders.slice(1) });
    await settle();
    expect(keys()).toEqual(["folder:b"]);
    engine({ type: "library_folder", ...FOLDER, id: "f9" });
    await settle();
    expect(bar()).toBeNull();
    expect(useLibrarySelection.getState().scope).toBe("");
  });

  it("albumok: a falon jelölhetők; a megnyitott album számai külön", async () => {
    const albums = [{ id: "a1", title: "Tizenegy lépés" }, { id: "a2", title: "Kőhíd" }];
    render("albums", { albums, albumsTotal: 2, currentAlbum: { id: "a1", title: "Tizenegy lépés", tracks: [{ id: "t1", title: "Egy" }, { id: "t2", title: "Kettő" }, { id: "t3", title: "Három" }] } });
    await click(all(".aq-zt-csempe-fo")[1]!, { ctrlKey: true });
    expect(keys()).toEqual(["album:a2"]);
    await click(all(".aq-zt-szam-fo")[0]!, { ctrlKey: true });
    await click(all(".aq-zt-szam-fo")[2]!, { shiftKey: true });
    expect(keys()).toEqual(["track:t1", "track:t2", "track:t3"]);
    await click(barButton("A sor végére"));
    expect(sent).toEqual([{ type: "queue_add", next: false, source: "tracks", ids: ["t1", "t2", "t3"] }]);
  });
});

describe("a lista és a sor elemei", () => {
  const LIST = { id: "p1", name: "Péntek este", smart: false, items: [{ id: "t1", title: "Egy" }, { id: "t2", title: "Kettő" }, { id: "t9", title: "Elveszett", available: false }] };

  it("saját lista eleme: lejátszás, sor, másik lista, rendezés, törlés; a hiányzó fájl nem adható tovább", async () => {
    render("lists", { currentPlaylist: LIST });
    await rightClick(all(".aq-zt-tsor")[0]!);
    expect(items()).toEqual(["Lejátszás", "Következőként", "A sor végére", "Másik listához", "Kijelölés", "Feljebb", "Lejjebb", "Törlés a listából"]);
    expect(item("Feljebb").getAttribute("aria-disabled")).toBe("true");
    await click(item("Lejjebb"));
    expect(sent.at(-1)).toEqual({ type: "playlist_move", id: "p1", from: 0, to: 1 });
    await rightClick(all(".aq-zt-tsor")[2]!);
    expect(items()).toEqual(["Feljebb", "Lejjebb", "Törlés a listából"]);
  });

  it("okos lista elemén nincs rendezés és törlés; a sor elemén ott a listához adás", async () => {
    render("lists", { currentPlaylist: { ...LIST, smart: true } });
    await rightClick(all(".aq-zt-tsor")[0]!);
    expect(items()).toEqual(["Lejátszás", "Következőként", "A sor végére", "Másik listához"]);
    act(() => usePlayerStore.setState({ libTab: "queue", queueItems: LIST.items as never, queueIndex: 0 }));
    await rightClick(all(".aq-zt-ssor")[1]!);
    expect(items()).toEqual(["Lejátszás", "Listához adás", "Feljebb", "Lejjebb", "Eltávolítás"]);
  });
});

describe("a sorba tétel visszajelzése", () => {
  const items = (n: number) => Array.from({ length: n }, (_, i) => ({ id: `q${i}`, title: `q${i}` }));
  it("csak a motor válasza után jelenik meg; más okból frissült sor nem számít annak", async () => {
    folders();
    engine({ type: "queue", items: items(3) });
    await rightClick(tile(0));
    await click(item("A sor végére"));
    expect(toasts()).toEqual([]);
    engine({ type: "queue", items: items(3) });
    expect(toasts()).toEqual([]);
    engine({ type: "queue", items: items(9) });
    expect(toasts()).toEqual(["A sorba került"]);
  });

  it("elutasításnál azt írja ki; több üzenetnél az utolsó válasz után, egyszer", async () => {
    folders();
    await click(tile(0).querySelector('[role="checkbox"]')!);
    await click(tile(1).querySelector('[role="checkbox"]')!);
    await click(barButton("A sor végére"));
    expect(sent).toHaveLength(2);
    engine({ type: "queue", items: items(5) });
    expect(toasts()).toEqual([]);
    engine({ type: "queue_result", ok: false, error: "full" });
    expect(toasts()).toEqual(["Nem sikerült mindent a sorba tenni."]);
  });
});

it("az új motornak az egymás utáni azonos fajtájú források egybe kerülnek: sok ezer album is belefér az üzenetbe", () => {
  const T = (kind: "track" | "folder" | "album", id: string) => ({ kind, id, title: id });
  expect(newSources([T("album", "a"), T("album", "b"), T("folder", "f"), T("track", "1"), T("track", "2"), T("folder", "g"), T("folder", "h")])).toEqual([
    { source: "album", ids: ["a", "b"] }, { source: "folder", id: "f", deep: true, films: true }, { source: "tracks", ids: ["1", "2"] },
    { source: "folder", ids: ["g", "h"], deep: true, films: true }]);
  const many = newSources(Array.from({ length: 3000 }, (_, i) => T("album", `a${i}`)));
  expect(many).toHaveLength(1);
  expect(many[0]!.ids).toHaveLength(3000);
});

it("a régi motornak az egymás utáni számok és filmek egy üzenetbe kerülnek, a sorrend megmarad", () => {
  const T = (kind: "track" | "video" | "folder" | "album", id: string) => ({ kind, id, title: id });
  expect(oldSources([T("track", "1"), T("track", "2"), T("folder", "f"), T("video", "v_1"), T("track", "3")])).toEqual([
    { source: "tracks", ids: ["1", "2"] }, { source: "folder", id: "f" }, { source: "videos", ids: ["v_1"] }, { source: "tracks", ids: ["3"] }]);
});
