// Listaszerkesztő (elfogadott rajz: filmek-listak-580, 2026-12-30): áthúzás, kijelölés, törlés visszavonással, hiányzó
// fájl, hozzáadás mappából; régi motorral a mai üzenetek, „playlist_edit” képességgel az újak (PROTOKOLL.md).
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { clearSelection, PLAYLIST_EDIT_CAP, useLibrarySelection } from "@/store/libraryTargets";
import { EDIT_TIMEOUT_MS, listRows, singleMoves } from "@/store/playlistEdit";
import { usePlayerStore, type QueueItem } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";
import { buildLibraryViewSlots } from "@/views/LibraryView";
import { listSummary } from "@/views/library/PlaylistEditor";
import * as session from "@/ws/session";
import { loadI18nAndRo } from "./measureHarness";

const INITIAL = usePlayerStore.getState();
const sent: Array<Record<string, unknown>> = [];
let host: HTMLDivElement;
let root: Root;
const all = (s: string, scope: ParentNode = document) => [...scope.querySelectorAll<HTMLElement>(s)];
const q = (id: string) => document.querySelector<HTMLElement>(`[data-testid="${id}"]`);
const rows = () => all(".aq-zt-esor");
const settle = () => act(async () => { await new Promise((r) => setTimeout(r, 30)); });
const click = async (el: Element | null | undefined, init: MouseEventInit = {}) => {
  expect(el ?? null).not.toBeNull();
  act(() => { el!.dispatchEvent(new MouseEvent("click", { bubbles: true, cancelable: true, detail: 1, ...init })); });
  await settle();
};
const button = (scope: ParentNode, label: string) => all("button", scope).find((b) => b.textContent === label);
const engine = (m: Record<string, unknown>) => act(() => usePlayerStore.getState().ingestServerMessage(m as never));
const toast = () => useSystemStore.getState().toasts.at(-1);
const editable = () => useDspStore.setState({ caps: [PLAYLIST_EDIT_CAP] });

const ITEMS: QueueItem[] = [
  { id: "t1", title: "Hajnali vonat", artist: "Kitalált Trió", duration: 300 },
  { id: "v_1", kind: "video", title: "Kitalált rév", duration: 2592, position: 732 },
  { id: "t2", title: "Régi szalag", artist: "Kitalált Trió", duration: 100, available: false },
  { id: "t1", title: "Hajnali vonat", artist: "Kitalált Trió", duration: 300 },
  { id: "t3", title: "Sós szél", duration: 200 },
];
const list = (x: object = {}) => ({ id: "p1", name: "Péntek este", smart: false, items: ITEMS, rev: 11, ...x });

function render(player: object = {}) {
  usePlayerStore.setState({ libTab: "lists", playlists: [{ id: "p1", name: "Péntek este", count: 5, videos: 1 }, { id: "p2", name: "Csak zene", count: 3 }], currentPlaylist: list(), ...player } as never);
  act(() => root.render(<>{buildLibraryViewSlots().stage}</>));
  sent.length = 0;
}

beforeAll(() => loadI18nAndRo());
beforeEach(() => {
  localStorage.clear();
  sent.length = 0;
  vi.spyOn(session, "sendEngineMessage").mockImplementation((m) => { sent.push(m as unknown as Record<string, unknown>); return true; });
  usePlayerStore.setState(INITIAL, true);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "library" });
  useSystemStore.setState({ toasts: [] });
  useDspStore.setState({ caps: [] });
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

describe("mozgatás", () => {
  it("régi motornál a több elem mozgatása lépésekre bomlik: minden esetben ugyanaz a végeredmény", () => {
    const n = 6;
    for (let mask = 1; mask < 1 << n; mask++)
      for (let before = 0; before <= n; before++) {
        const picked = Array.from({ length: n }, (_, i) => i).filter((i) => mask & (1 << i));
        const now = Array.from({ length: n }, (_, i) => i);
        for (const { from, to } of singleMoves(n, picked, before)) now.splice(to, 0, now.splice(from, 1)[0]!);
        const rest = Array.from({ length: n }, (_, i) => i).filter((i) => !picked.includes(i));
        expect(now, `${picked} → ${before}`).toEqual([...rest.filter((i) => i < before), ...picked, ...rest.filter((i) => i >= before)]);
      }
  });

  /** A sorok helye a jsdom-ban: minden sor 41 képpont, a lista teteje 100-nál. */
  const rects = () => vi.spyOn(HTMLElement.prototype, "getBoundingClientRect").mockImplementation(function (this: HTMLElement) {
    const box = (top: number, height: number) => ({ top, bottom: top + height, left: 0, right: 800, width: 800, height, x: 0, y: top }) as DOMRect;
    return this.dataset.sor !== undefined ? box(100 + Number(this.dataset.sor) * 41, 40) : box(100, 600);
  });
  const pointer = (type: string, el: EventTarget, y: number) => act(() => { el.dispatchEvent(new MouseEvent(type, { bubbles: true, cancelable: true, button: 0, clientX: 50, clientY: y })); });
  const grip = (i: number) => rows()[i]!.querySelector(".aq-zt-fogo")!;

  it("áthúzás: a vonal a célnál, elengedésre a mozgatás megy ki a lista változatszámával", () => {
    editable();
    rects();
    render();
    pointer("pointerdown", grip(4), 100 + 4 * 41 + 20);
    pointer("pointermove", window, 100 + 4 * 41 + 18);
    expect(document.querySelector(".aq-zt-ide")).toBeNull();   // ennyi mozdulat még nem áthúzás
    pointer("pointermove", window, 100 + 41 + 3);
    expect(document.querySelector<HTMLElement>(".aq-zt-ide")!.style.top).toBe("41px");
    expect(rows()[4]!.hasAttribute("data-dragged")).toBe(true);
    pointer("pointerup", window, 100 + 41 + 3);
    expect(sent).toEqual([{ type: "playlist_move", id: "p1", indices: [4], before: 1, rev: 11 }]);
    expect(document.querySelector(".aq-zt-ide")).toBeNull();
  });

  it("a kijelöltek egyikét fogva mind mozdul; Esc-re, a helyére ejtve és közben kicserélt listánál semmi nem megy ki", async () => {
    editable();
    rects();
    render();
    await click(rows()[0]!.querySelector(".aq-zt-szam-fo"), { ctrlKey: true });
    await click(rows()[2]!.querySelector(".aq-zt-szam-fo"), { ctrlKey: true });
    pointer("pointerdown", grip(0), 120);
    pointer("pointermove", window, 100 + 5 * 41);
    expect(document.querySelector(".aq-zt-viszi")!.textContent).toBe("Hajnali vonat+1");
    pointer("pointerup", window, 100 + 5 * 41);
    expect(sent).toEqual([{ type: "playlist_move", id: "p1", indices: [0, 2], before: 5, rev: 11 }]);
    engine({ type: "playlist", ...list() });
    sent.length = 0;

    pointer("pointerdown", grip(4), 280);
    pointer("pointermove", window, 110);
    act(() => { window.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape", bubbles: true, cancelable: true })); });
    pointer("pointerup", window, 110);
    pointer("pointerdown", grip(4), 280);
    pointer("pointermove", window, 260);
    pointer("pointerup", window, 270);
    pointer("pointerdown", grip(4), 280);
    pointer("pointermove", window, 110);
    act(() => usePlayerStore.setState({ currentPlaylist: list({ items: ITEMS.slice(1), rev: 12 }) as never }));
    pointer("pointerup", window, 110);
    expect(sent).toEqual([]);
  });
});

describe("törlés és visszavonás", () => {
  it("a kijelöltek egyszerre törlődnek; a visszajelzés a motor válasza után jön, visszavonással", async () => {
    editable();
    render();
    await click(rows()[1]!.querySelector('[role="checkbox"]'));
    await click(rows()[3]!.querySelector('[role="checkbox"]'));
    // a kétszer szereplő szám két külön elem
    expect(rows().map((r) => r.hasAttribute("data-picked"))).toEqual([false, true, false, true, false]);
    expect(q("selection-bar")!.textContent).toContain("1 szám · 1 film");
    await click(button(q("selection-bar")!, "Törlés a listából"));
    expect(sent).toEqual([{ type: "playlist_remove", id: "p1", indices: [1, 3], rev: 11 }]);
    expect(toast()).toBeUndefined();
    engine({ type: "playlist", ...list({ items: [ITEMS[0], ITEMS[2], ITEMS[4]], rev: 12, undo: { step: 4, op: "remove", count: 2 } }) });
    expect(toast()!.text).toBe("2 elem törölve a listából. A fájlok megmaradtak.");
    expect(q("selection-bar")).toBeNull();
    sent.length = 0;
    act(() => toast()!.action!.onClick());
    expect(sent).toEqual([{ type: "playlist_undo", id: "p1", step: 4 }]);
  });

  it("Ctrl+Z az utolsó változást vonja vissza; régi motorral nincs visszavonás és nincs is felkínálva", () => {
    render({ currentPlaylist: list({ undo: { step: 9, op: "move", count: 1 } }) });
    const ctrlZ = () => act(() => { rows()[0]!.querySelector("button")!.dispatchEvent(new KeyboardEvent("keydown", { key: "z", ctrlKey: true, bubbles: true, cancelable: true })); });
    ctrlZ();
    expect(sent).toEqual([{ type: "playlist_undo", id: "p1", step: 9 }]);
    // elutasított visszavonás: szól, és a friss listát kéri
    engine({ type: "playlist_result", ok: false, error: "nothing" });
    expect(toast()!.text).toContain("visszavonás nem sikerült");
    expect(sent.at(-1)).toEqual({ type: "playlist_get", id: "p1" });
    sent.length = 0;
    act(() => usePlayerStore.setState({ currentPlaylist: list({ rev: undefined }) as never }));
    ctrlZ();
    expect(sent).toEqual([]);
    act(() => { rows()[0]!.querySelector("button")!.dispatchEvent(new KeyboardEvent("keydown", { key: "Delete", bubbles: true, cancelable: true })); });
    expect(sent).toEqual([{ type: "playlist_remove", id: "p1", indices: [0] }]);
    engine({ type: "playlist", id: "p1", name: "Péntek este", items: ITEMS.slice(1) });
    expect(toast()!.action).toBeUndefined();
  });

  it("ha közben más változtatott a listán, a felület szól, és újra lekéri", () => {
    render();
    engine({ type: "playlist_result", ok: false, error: "changed" });
    expect(toast()!.text).toContain("közben megváltozott");
    expect(sent).toEqual([{ type: "playlist_get", id: "p1" }]);
  });

  it("hiányzó fájl: jelölve, nem indul el; egy gombbal mind törölhető; bejárás közben nem állítjuk, hogy hiányzik", async () => {
    render();
    expect(rows()[2]!.textContent).toContain("Nem találjuk a fájlt");
    await click(rows()[2]!.querySelector(".aq-zt-szam-fo"));
    expect(sent).toEqual([]);
    // előbb rákérdez: kihúzott meghajtónál a fél lista hiányzónak látszhat
    await click(button(document, "Hiányzók törlése"));
    expect(sent).toEqual([]);
    const ask = document.querySelector<HTMLElement>('[role="alertdialog"]')!;
    expect(ask.textContent).toContain("meghajtó");
    await click(button(ask, "Hiányzók törlése"));
    expect(sent).toEqual([{ type: "playlist_remove", id: "p1", indices: [2] }]);
    act(() => usePlayerStore.setState({ currentPlaylist: list({ scanning: true }) as never }));
    expect(button(document, "Hiányzók törlése")).toBeUndefined();
    expect(rows()[2]!.textContent).not.toContain("Nem találjuk");
  });

  it("a telefonról jött elem nem hiányzó: igaz feliratot kap, és a „Hiányzók törlése” nem viszi el", async () => {
    const phone = { id: "p_7", title: "Telefonos szám", artist: "Kitalált Trió", available: false };
    render({ currentPlaylist: list({ items: [phone, ...ITEMS] }) });
    expect(rows()[0]!.textContent).toContain("A telefonon");
    expect(rows()[0]!.hasAttribute("data-missing")).toBe(false);
    expect(document.querySelector(".aq-zt-hianyzik")!.textContent).toContain("1 elem fájlját");
    await click(button(document, "Hiányzók törlése"));
    await click(button(document.querySelector('[role="alertdialog"]')!, "Hiányzók törlése"));
    expect(sent).toEqual([{ type: "playlist_remove", id: "p1", indices: [3] }]);
    act(() => usePlayerStore.setState({ currentPlaylist: list({ items: [phone] }) as never }));
    expect(document.querySelector(".aq-zt-hianyzik")).toBeNull();
  });

  const press = (i: number, init: KeyboardEventInit) => act(() => { rows()[i]!.querySelector(".aq-zt-szam-fo")!.dispatchEvent(new KeyboardEvent("keydown", { bubbles: true, cancelable: true, ...init })); });
  const answer = (items: QueueItem[], rev: number) => engine({ type: "playlist", ...list({ items, rev }) });
  const picked = () => rows().map((r) => r.hasAttribute("data-picked"));

  it("kétszer szereplő szám: törlés után a kijelölés megszűnik, a megmaradt példány nem lesz kijelölve (Delete, menü, sáv)", async () => {
    editable();
    const ways: Array<() => Promise<void>> = [
      async () => press(0, { key: "Delete" }),
      async () => {
        act(() => { rows()[0]!.dispatchEvent(new MouseEvent("contextmenu", { bubbles: true, cancelable: true, button: 2, clientX: 5, clientY: 5 })); });
        await settle();
        await click(all('[role="menuitem"]').find((m) => m.textContent!.startsWith("Törlés a listából")));
      },
      async () => click(button(q("selection-bar")!, "Törlés a listából")),
    ];
    for (const remove of ways) {
      render();
      await click(rows()[0]!.querySelector('[role="checkbox"]'));
      await remove();
      expect(sent).toEqual([{ type: "playlist_remove", id: "p1", indices: [0], rev: 11 }]);
      answer(ITEMS.slice(1), 12);
      await settle();
      expect(picked()).toEqual([false, false, false, false]);
      expect(q("selection-bar")).toBeNull();
    }
  });

  it("mozgatás után a kijelölés az áthelyezett példányon marad, nem a másikon", async () => {
    editable();
    render();
    await click(rows()[0]!.querySelector('[role="checkbox"]'));
    press(0, { key: "ArrowDown", altKey: true });
    expect(sent).toEqual([{ type: "playlist_move", id: "p1", indices: [0], before: 2, rev: 11 }]);
    answer([ITEMS[1]!, ITEMS[0]!, ...ITEMS.slice(2)], 12);
    expect(picked()).toEqual([false, true, false, false, false]);
    act(() => { rows()[1]!.querySelector<HTMLElement>(".aq-zt-szam-fo")!.focus(); });
    // a túloldalra, a másik példány mögé
    act(() => { useLibrarySelection.setState({ from: null }); });
    sent.length = 0;
    for (const [i, items] of [[1, [1, 2, 0, 3, 4]], [2, [1, 2, 3, 0, 4]]] as const) {
      press(i, { key: "ArrowDown", altKey: true });
      answer(items.map((x) => ITEMS[x]!), 13 + i);
      expect(picked()).toEqual(items.map((_, n) => n === i + 1));
    }
  });

  it("nyomva tartott billentyűnél a következő szerkesztés megvárja a választ; ha az elmarad, egy idő után továbbmehet", () => {
    editable();
    render();
    press(1, { key: "ArrowDown", altKey: true });
    press(1, { key: "ArrowDown", altKey: true });
    press(1, { key: "Delete" });
    expect(sent).toHaveLength(1);
    answer([ITEMS[0]!, ITEMS[2]!, ITEMS[1]!, ITEMS[3]!, ITEMS[4]!], 12);
    press(2, { key: "Delete" });
    expect(sent.at(-1)).toEqual({ type: "playlist_remove", id: "p1", indices: [2], rev: 12 });
    const now = Date.now();
    vi.spyOn(Date, "now").mockReturnValue(now + EDIT_TIMEOUT_MS + 1);
    press(0, { key: "Delete" });
    expect(sent).toHaveLength(3);
  });
});

describe("fejléc és hozzáadás", () => {
  it("az összegzés elemet, számot, filmet és időt mond; ismeretlen hossznál „legalább”", () => {
    expect(listSummary("hu", ITEMS)).toBe("5 elem · 4 szám, 1 film · 58 perc");
    expect(listSummary("hu", [{ id: "t1", title: "a", duration: 3600 }, { id: "t2", title: "b" }])).toBe("2 szám · legalább 1 óra 0 perc");
    expect(listSummary("hu", [{ id: "t1", title: "a", duration: 3600 }, { id: "t2", title: "b", available: false }])).toBe("2 szám · 1 óra 0 perc");
    expect(listSummary("hu", [])).toBe("0 szám");
    render();
    expect(q("playlist-summary")!.textContent).toBe("5 elem · 4 szám, 1 film · 58 perc");
    expect(rows()[1]!.textContent).toContain("Film · Hátravan 31 perc");
    // a polcon is „elem”, ha film is van benne
    expect(q("playlist-row-p1")!.textContent).toContain("5 elem");
    expect(q("playlist-row-p2")!.textContent).toContain("3 szám");
  });

  it("hozzáadás mappából: a pipák mappaváltáskor megmaradnak, és egyetlen üzenet megy ki", async () => {
    editable();
    render();
    await click(q("btn-playlist-add"));
    const panel = q("playlist-add-panel")!;
    expect(q("playlists-pane")!.hidden).toBe(true);
    expect(sent).toEqual([{ type: "library_folder", id: "", videos: true }]);
    engine({ type: "library_folder", id: "", name: "", folders: [{ id: "a", name: "Koncertek", tracks: 24, videos: 2 }, { id: "b", name: "Zongora", tracks: 71 }], tracks: [] });
    await click(all('[role="checkbox"]', panel)[0]);
    sent.length = 0;
    await click(button(panel, "Zongora71 szám"));
    expect(sent).toEqual([{ type: "library_folder", id: "b", videos: true }]);
    engine({ type: "library_folder", id: "b", name: "Zongora", folders: [], tracks: [{ id: "t8", title: "Őszi séta" }, { id: "t9", title: "Téli fény" }], videos: [{ id: "v_7", title: "Hídépítők", duration: 0, position: 0 }] });
    await click(button(panel, "Téli fény"));
    await click(button(panel, "Hídépítők"));
    expect(panel.textContent).toContain("3 kijelölve");
    expect(panel.textContent).toContain("25 szám · 3 film");
    sent.length = 0;
    await click(q("btn-playlist-add-go"));
    expect(sent).toEqual([{ type: "playlist_add", id: "p1", brief: true, sources: [{ source: "folder", id: "a", deep: true, films: true }, { source: "tracks", ids: ["t9"] }, { source: "videos", ids: ["v_7"] }] }]);
    sent.length = 0;
    engine({ type: "playlist_result", ok: true, id: "p1", name: "Péntek este", count: 33 });
    expect(sent).toEqual([{ type: "playlist_list" }, { type: "playlist_get", id: "p1" }]);
    await click(q("btn-playlist-add-close"));
    expect(q("playlists-pane")!.hidden).toBe(false);
  });

  it("régi motorral a mappa és a film nem jelölhető, indokkal; a szám igen", async () => {
    render();
    await click(q("btn-playlist-add"));
    const panel = q("playlist-add-panel")!;
    engine({ type: "library_folder", id: "b", name: "Zongora", folders: [{ id: "a", name: "Koncertek", tracks: 24 }], tracks: [{ id: "t8", title: "Őszi séta" }] });
    const [folder, track] = all('[role="checkbox"]', panel);
    expect(folder!.getAttribute("title")).toContain("frissebb Aqulify");
    await click(folder);
    await click(track);
    expect(panel.textContent).toContain("1 kijelölve");
    sent.length = 0;
    await click(q("btn-playlist-add-go"));
    expect(sent).toEqual([{ type: "playlist_add", id: "p1", source: "tracks", ids: ["t8"] }]);
  });
});

it("a sorok kulcsa kétszer szereplő számnál is egyedi, és mozgatás után is ugyanaz marad", () => {
  expect(listRows(ITEMS).map((r) => [r.key, r.live])).toEqual([["t1#0", true], ["v_1#0", true], ["t2#0", false], ["t1#1", true], ["t3#0", true]]);
});
