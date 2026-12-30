// A Zenetár Mappák, Listák, Sor és Rádió füle az elfogadott rajz szerint (zenetar-fulek, 2026-12-24): mi hol áll,
// nézetenként egy telt gomb, a díszek nem szólnak a képernyőolvasónak, és a műveletek ugyanazt küldik a motornak,
// mint eddig. A vezérlők teljes bejárását (minden gomb üzenete) a tesztkor-nezetek-bejaras.test.tsx végzi.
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
import { usePlayerStore, type LibrarySubTab, type QueueItem } from "@/store/playerStore";
import { buildLibraryViewSlots } from "@/views/LibraryView";
import { folderSpines } from "@/views/library/FoldersPane";
import { stripWeights } from "@/views/library/QueueFullPane";
import { stationTone } from "@/views/library/RadioPane";
import { loadI18nAndRo } from "./measureHarness";

const INITIAL = usePlayerStore.getState();
let container: HTMLDivElement;
let root: Root;
const q = (id: string) => document.querySelector(`[data-testid="${id}"]`) as HTMLElement | null;
const click = (el: Element | null | undefined) => {
  expect(el ?? null).not.toBeNull();
  act(() => (el as HTMLElement).click());
};
const gomb = (scope: ParentNode, felirat: string) =>
  Array.from(scope.querySelectorAll("button")).find(
    (b) => (b.getAttribute("aria-label") ?? b.textContent?.trim()) === felirat
  ) ?? null;
const menupont = (felirat: string) =>
  Array.from(document.querySelectorAll("[role=menuitem]")).find((m) => m.textContent?.trim() === felirat) ?? null;
const utolso = (type: string) => sent.filter((m) => m.type === type).at(-1);

// Kitalált adat
const SZAMOK: QueueItem[] = [
  { id: "t1", title: "Hajnali vonat", artist: "Kitalált Trió", album: "Tizenegy lépés", duration: 300 },
  { id: "t2", title: "Üveghegy", artist: "Kitalált Trió", album: "Tizenegy lépés", duration: 100 },
  { id: "t3", title: "Sós szél", artist: "Minta Máté", album: "Kőhíd" },
];
const MAPPA = {
  id: "f1",
  name: "Jazz",
  folders: [
    { id: "f2", name: "Kitalált Trió", tracks: 6 },
    { id: "f3", name: "Egy nagyon hosszú nevű mappa, amely két sorba is alig fér ki a dobozában", tracks: 480 },
    { id: "f4", name: "Számolatlan" },
  ],
  tracks: SZAMOK.map((s) => ({ ...s, available: true })),
};
const LISTAK = [
  { id: "p1", name: "Vasárnap reggel", count: 3 },
  { id: "p2", name: "Hosszú út", count: 42 },
  { id: "s1", name: "Legutóbb hozzáadott", smart: true, count: 25 },
];
const ALLOMASOK = [
  { id: "r1", name: "Tölgyfa Rádió", url: "https://adas.tolgyfa.example/elo.mp3" },
  { id: "r2", name: "Délibáb Jazz", url: "https://delibab.example/jazz.aac" },
  { id: "r3", name: "Kék Óra Klasszikus", url: "https://kekora.example/klasszikus.flac" },
];

function render(tab: LibrarySubTab, player: object = {}) {
  usePlayerStore.setState({ libTab: tab, ...player } as never);
  const slots = buildLibraryViewSlots();
  act(() =>
    root.render(
      <>
        {slots.toolbar}
        {slots.stage}
      </>
    )
  );
  sent.length = 0;
}

beforeAll(() => loadI18nAndRo());

beforeEach(() => {
  localStorage.clear();
  sent.length = 0;
  usePlayerStore.setState(INITIAL, true);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "library" });
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
});

describe("Mappák", () => {
  it("a lemezgerincek a darabszámból és az azonosítóból adódnak, legfeljebb heten, szűk magasságsávban", () => {
    expect(folderSpines("f2", undefined)).toEqual([]);
    expect(folderSpines("f2", 0)).toEqual([]);
    expect(folderSpines("f2", 3)).toHaveLength(3);
    expect(folderSpines("f2", 480)).toHaveLength(7);
    // ugyanaz a mappa mindig ugyanúgy néz ki
    expect(folderSpines("f2", 6)).toEqual(folderSpines("f2", 6));
    for (const g of folderSpines("akarmi", 480)) {
      expect(g.height).toBeGreaterThanOrEqual(30);
      expect(g.height).toBeLessThanOrEqual(46);
    }
  });

  it("megnyitott mappa: balra a dobozok és a számok, jobbra a kártya a névvel, az úttal és egy telt gombbal", () => {
    render("folders", {
      currentFolder: MAPPA,
      folderTrail: [
        { id: "f0", name: "zene" },
        { id: "f1", name: "Jazz" },
      ],
    });
    const nezet = q("folders-pane")!;
    expect(nezet.getAttribute("data-open")).toBe("true");
    // a doboz rajza dísz; a gomb szövege a név és a darabszám
    const dobozok = Array.from(nezet.querySelectorAll(".aq-zt-mcsempe"));
    expect(dobozok).toHaveLength(3);
    expect(dobozok[0]!.querySelector(".aq-zt-mforma")!.getAttribute("aria-hidden")).toBe("true");
    expect(dobozok[0]!.querySelectorAll(".aq-zt-gerincek > i")).toHaveLength(6);
    expect(dobozok[0]!.querySelector("button")!.textContent).toBe("Kitalált Trió6 szám");
    // ahol a motor nem ad darabszámot, ott nincs szám és nincs gerinc
    expect(dobozok[2]!.querySelector("button")!.textContent).toBe("Számolatlan");
    expect(dobozok[2]!.querySelectorAll(".aq-zt-gerincek > i")).toHaveLength(0);
    // a hosszú név teljes szövege a buborékban is megvan
    expect(dobozok[1]!.querySelector("button")!.getAttribute("title")).toContain("két sorba is alig fér");

    const kartya = nezet.querySelector(".aq-zt-mkartya")!;
    expect(kartya.querySelector("h2")!.textContent).toBe("Jazz");
    // az út csak kijelzés: nincs benne gomb; az utolsó szint a mostani mappa
    const ut = kartya.querySelector(".aq-zt-ut")!;
    expect(ut.querySelectorAll("button, a")).toHaveLength(0);
    expect(Array.from(ut.children).map((d) => d.textContent)).toEqual(["Mappák", "zene", "Jazz"]);
    expect(ut.lastElementChild!.getAttribute("data-itt")).toBe("true");
    expect(nezet.querySelectorAll(".aq-btn-primary")).toHaveLength(1);

    click(gomb(kartya, "Lejátszás"));
    expect(utolso("queue_play")).toMatchObject({ source: "folder", id: "f1" });
    // a keverés külön üzenet (queue_shuffle), utána indul a mappa
    expect(utolso("queue_shuffle")).toMatchObject({ on: false });
    sent.length = 0;
    click(gomb(kartya, "Keverve"));
    expect(utolso("queue_shuffle")).toMatchObject({ on: true });
    expect(utolso("queue_play")).toMatchObject({ source: "folder", id: "f1" });
    click(dobozok[0]!.querySelector("button"));
    expect(utolso("library_folder")).toMatchObject({ id: "f2" });
    // a szám a mappából indul, attól a számtól
    click(nezet.querySelectorAll(".aq-zt-szam")[1]!.querySelector("button"));
    expect(utolso("queue_play")).toMatchObject({ source: "folder", id: "f1", start: "t2" });
    // a „Vissza” egy szinttel feljebb visz: az előbb megnyitott almappából (f2) a szülőjébe (f1)
    click(q("btn-folder-up"));
    expect(utolso("library_folder")).toMatchObject({ id: "f1" });
    click(q("btn-folder-up"));
    expect(utolso("library_folder")).toMatchObject({ id: "f0" });
  });

  it("a gyökérben nincs megnyitott mappa: a tartalom a teljes szélességet kapja; az üres mappa szóval jelez", () => {
    render("folders", { currentFolder: { id: "", name: "", folders: MAPPA.folders, tracks: [] }, folderTrail: [] });
    expect(q("folders-pane")!.getAttribute("data-open")).toBe("false");
    expect(q("folders-pane")!.querySelector(".aq-zt-mkartya")).toBeNull();
    expect(q("btn-folder-up")).toBeNull();
    act(() => usePlayerStore.setState({ currentFolder: { id: "", name: "", folders: [], tracks: [] } as never }));
    expect(q("folders-pane")!.textContent).toContain("Ez a mappa üres.");
  });

  it("több száz mappa és szám is megjelenik, a szóló szám sora ki van emelve", () => {
    const sok = Array.from({ length: 300 }, (_, i) => ({ id: `m${i}`, name: `Mappa ${i + 1}`, tracks: i }));
    const szamok = Array.from({ length: 400 }, (_, i) => ({ id: `s${i}`, title: `Szám ${i + 1}`, duration: 200 + i }));
    render("folders", {
      currentFolder: { id: "f1", name: "Sok", folders: sok, tracks: szamok },
      folderTrail: [{ id: "f1", name: "Sok" }],
      media: { ...INITIAL.media, available: true },
      queueItems: [{ id: "s7", title: "Szám 8" }],
      queueIndex: 0,
    });
    expect(q("folders-pane")!.querySelectorAll(".aq-zt-mcsempe")).toHaveLength(300);
    const sorok = q("folders-pane")!.querySelectorAll(".aq-zt-szam");
    // 200 sor fölött csak a látható sorok épülnek fel; a lista hosszát minden sor közli (zenetar-hosszu-lista.test.tsx)
    expect(sorok.length).toBeGreaterThan(7);
    expect(sorok[0]!.getAttribute("aria-setsize")).toBe("400");
    expect(sorok[7]!.getAttribute("aria-posinset")).toBe("8");
    expect(sorok[7]!.getAttribute("data-playing")).toBe("true");
    expect(sorok[7]!.querySelector("button")!.getAttribute("aria-current")).toBe("true");
    expect(q("folders-pane")!.querySelectorAll('[data-playing="true"]')).toHaveLength(1);
  });
});

describe("Listák", () => {
  it("polc: fent az okos listák csempéi, alattuk a saját listák; megnyitott lista nélkül nincs telt gomb", () => {
    render("lists", { playlists: LISTAK });
    const polc = q("playlists-pane")!;
    expect(polc.parentElement!.getAttribute("data-open")).toBe("false");
    expect(q("playlist-detail-view")).toBeNull();
    expect(q("playlist-row-s1")!.classList.contains("aq-zt-okos")).toBe(true);
    expect(q("playlist-row-p1")!.classList.contains("aq-zt-lsor")).toBe(true);
    expect(q("playlist-row-p1")!.querySelector("button")!.textContent).toBe("Vasárnap reggel3 szám");
    expect(polc.querySelectorAll(".aq-btn-primary")).toHaveLength(0);
    // minden listának megvan a „Továbbiak” menüje (az okosnak is)
    expect(polc.querySelectorAll('button[aria-label="Továbbiak"]')).toHaveLength(3);
    click(q("playlist-row-p2")!.querySelector("button"));
    expect(utolso("playlist_get")).toMatchObject({ id: "p2" });
  });

  it("lista nélkül az „Új lista” a telt gomb", () => {
    render("lists", { playlists: [] });
    expect(q("playlists-pane")!.textContent).toContain("Még nincs lista.");
    expect(q("btn-playlist-new")!.classList.contains("aq-btn-primary")).toBe(true);
    expect(q("btn-playlist-new-smart")!.classList.contains("aq-btn-primary")).toBe(false);
  });

  it("megnyitott saját lista: a polc megmarad, a kártyán egy telt gomb; a sorműveletek névvel, a motor üzeneteivel", () => {
    render("lists", { playlists: LISTAK, currentPlaylist: { id: "p1", name: "Vasárnap reggel", items: SZAMOK } });
    expect(q("playlists-pane")).not.toBeNull();
    expect(q("playlist-row-p1")!.getAttribute("data-selected")).toBe("true");
    expect(q("playlist-row-p1")!.querySelector("button")!.getAttribute("aria-current")).toBe("true");
    const kartya = q("playlist-detail-view")!;
    expect(kartya.querySelector("h2")!.textContent).toBe("Vasárnap reggel");
    expect(kartya.parentElement!.querySelectorAll(".aq-btn-primary")).toHaveLength(1);
    expect(gomb(kartya, "Szabályok")).toBeNull();
    // az oszlopfejléc csak a szemnek szól
    expect(kartya.querySelector(".aq-zt-tfej")!.getAttribute("aria-hidden")).toBe("true");
    expect(kartya.querySelector(".aq-zt-tfej")!.textContent).toBe("#CímElőadóHossz");

    const sorok = Array.from(kartya.querySelectorAll(".aq-zt-tsor"));
    expect(sorok).toHaveLength(3);
    expect(sorok[0]!.querySelector("button")!.textContent).toBe("1Hajnali vonatKitalált Trió");
    // a sorműveletek a „…” menüben és billentyűn vannak (rajz: filmek-listak-580); a széleken nincs hova mozgatni
    const billentyu = (i: number, init: KeyboardEventInit) =>
      act(() => { sorok[i]!.querySelector("button")!.dispatchEvent(new KeyboardEvent("keydown", { bubbles: true, cancelable: true, ...init })); });
    for (const s of sorok) expect(gomb(s, "Továbbiak")).not.toBeNull();
    billentyu(0, { key: "ArrowUp", altKey: true });
    billentyu(2, { key: "ArrowDown", altKey: true });
    expect(utolso("playlist_move")).toBeUndefined();
    billentyu(1, { key: "ArrowUp", altKey: true });
    expect(utolso("playlist_move")).toMatchObject({ id: "p1", from: 1, to: 0 });
    // a következő szerkesztés a motor válasza után mehet
    act(() => usePlayerStore.getState().ingestServerMessage({ type: "playlist", id: "p1", name: "Vasárnap reggel", items: SZAMOK } as never));
    billentyu(1, { key: "Delete" });
    expect(utolso("playlist_remove")).toMatchObject({ id: "p1", indices: [1] });
    click(sorok[2]!.querySelector("button"));
    expect(utolso("queue_play")).toMatchObject({ source: "playlist", id: "p1", start: "t3" });
    click(gomb(kartya, "Lejátszás"));
    expect(utolso("queue_play")).toMatchObject({ source: "playlist", id: "p1" });
  });

  it("megnyitott okos lista: megjegyzés és „Szabályok”, sorműveletek nélkül", () => {
    render("lists", {
      playlists: LISTAK,
      currentPlaylist: { id: "s1", name: "Legutóbb hozzáadott", smart: true, items: SZAMOK },
    });
    const kartya = q("playlist-detail-view")!;
    expect(kartya.textContent).toContain("Okos lista: a tartalmát a PC a szabályok szerint számolja.");
    expect(gomb(kartya, "Szabályok")).not.toBeNull();
    // okos listában nincs fogó és pipa sem
    expect(kartya.querySelectorAll(".aq-zt-tsor :is(.aq-zt-fogo, [role=checkbox])")).toHaveLength(0);
    expect(q("playlist-row-s1")!.getAttribute("data-selected")).toBe("true");
  });
});

describe("Sor", () => {
  it("az időszalag súlya a szám hossza; az ismeretlen hossz az ismertek átlagát kapja, és meg van jelölve", () => {
    expect(stripWeights(SZAMOK)).toEqual([
      { weight: 300, known: true },
      { weight: 100, known: true },
      { weight: 200, known: false },
    ]);
    // ha egy hossz sem ismert, minden darab egyforma
    expect(stripWeights([{ id: "a", title: "A" }, { id: "b", title: "B", duration: 0 }]).map((w) => w.weight)).toEqual([1, 1]);
    expect(stripWeights([])).toEqual([]);
  });

  it("egy kártya: darabszám, műveletek, időszalag, sor; a szóló sor kiemelt, az elhangzottak jelöltek", () => {
    render("queue", { queueItems: SZAMOK, queueCount: 3, queueIndex: 1 });
    const kartya = q("queue-full-pane")!;
    expect(kartya.querySelector("h2")!.textContent).toBe("3 szám");
    // a Sor nézetben nincs telt gomb (a rajz szerint)
    expect(kartya.querySelectorAll(".aq-btn-primary")).toHaveLength(0);
    const szalag = q("queue-strip")!;
    expect(szalag.getAttribute("aria-hidden")).toBe("true");
    const darabok = Array.from(szalag.querySelectorAll(".aq-zt-szalag-csik > span")) as HTMLElement[];
    expect(darabok.map((d) => d.getAttribute("data-state"))).toEqual(["past", "now", null]);
    expect(darabok.map((d) => d.style.flexGrow)).toEqual(["300", "100", "200"]);
    expect(darabok.map((d) => d.getAttribute("data-known"))).toEqual([null, null, "false"]);
    expect(Array.from(szalag.querySelectorAll(".aq-zt-szalag-szamok > span")).map((s) => s.textContent)).toEqual(["1", "2", "3"]);

    const sorok = Array.from(kartya.querySelectorAll(".aq-zt-ssor"));
    expect(sorok.map((s) => s.getAttribute("data-state"))).toEqual(["past", "now", null]);
    expect(sorok[1]!.querySelector("button")!.getAttribute("aria-current")).toBe("true");
    // borító nélkül a cím kezdőbetűi állnak a szóló sorban; a betűjel nem része a gomb szövegének
    expect(sorok[1]!.querySelector(".aq-zt-monogram")!.getAttribute("data-jel")).toBe("ÜV");
    expect(sorok[1]!.querySelector("button")!.textContent).toBe("ÜveghegyKitalált Trió — Tizenegy lépés");
    expect(sorok[0]!.querySelector(".aq-zt-borito")).toBeNull();

    click(sorok[2]!.querySelector("button"));
    expect(utolso("queue_jump")).toMatchObject({ index: 2 });
    click(gomb(sorok[2]!, "Feljebb"));
    expect(utolso("queue_move")).toMatchObject({ from: 2, to: 1 });
    click(gomb(sorok[0]!, "Eltávolítás"));
    expect(utolso("queue_remove")).toMatchObject({ index: 0 });
    expect((gomb(sorok[0]!, "Feljebb") as HTMLButtonElement).disabled).toBe(true);
    expect((gomb(sorok[2]!, "Lejjebb") as HTMLButtonElement).disabled).toBe(true);
  });

  it("a szóló szám borítója a lejátszóé; a kitöltés csak ismert hossznál és a beépített lejátszónál jelenik meg", () => {
    const media = { ...INITIAL.media, available: true, playing: false, position: 25, duration: 100, positionAtMs: Date.now() };
    render("queue", { queueItems: SZAMOK, queueCount: 3, queueIndex: 1, media, mediaArtUrl: "data:image/png;base64,AAAA" });
    const most = () => q("queue-strip")!.querySelector('.aq-zt-szalag-csik > span[data-state="now"]') as HTMLElement;
    expect((most().querySelector("i") as HTMLElement).style.width).toBe("25%");
    expect(q("queue-full-pane")!.querySelector(".aq-zt-ssor[data-state=now] img")).not.toBeNull();
    // élő adásnál (rádió) a sor nem szól: nincs kitöltés és nincs idegen borító
    act(() => usePlayerStore.setState({ media: { ...media, live: true } }));
    expect(most().querySelector("i")).toBeNull();
    expect(q("queue-full-pane")!.querySelector(".aq-zt-ssor[data-state=now] img")).toBeNull();
    // ismeretlen hosszúságú szóló számnál a darab csíkozott, kitöltés nélkül
    act(() => usePlayerStore.setState({ media, queueIndex: 2 }));
    expect(most().getAttribute("data-known")).toBe("false");
    expect(most().querySelector("i")).toBeNull();
  });

  it("egyetlen szám és ötszáz szám: a szalag és a sor is megjelenik; hosszú sornál számok helyett a hely áll", () => {
    render("queue", { queueItems: [SZAMOK[0]], queueCount: 1, queueIndex: 0 });
    expect(q("queue-strip")!.querySelectorAll(".aq-zt-szalag-csik > span")).toHaveLength(1);
    expect(q("queue-strip")!.getAttribute("data-density")).toBeNull();
    const sor = q("queue-full-pane")!.querySelector(".aq-zt-ssor")!;
    expect((gomb(sor, "Feljebb") as HTMLButtonElement).disabled).toBe(true);
    expect((gomb(sor, "Lejjebb") as HTMLButtonElement).disabled).toBe(true);

    const sok = Array.from({ length: 500 }, (_, i) => ({ id: `s${i}`, title: `Szám ${i + 1}`, duration: i % 9 === 0 ? undefined : 120 + i }));
    act(() => usePlayerStore.setState({ queueItems: sok, queueCount: 500, queueIndex: 2 }));
    // rés nélküli szalag: az elhangzottak, a szóló és a hátralévők egy-egy darab, a súlyuk a számaiké együtt
    const suly = stripWeights(sok).map((w) => w.weight);
    const ossz = (a: number, b: number) => suly.slice(a, b).reduce((x, y) => x + y, 0);
    const darabok = [...q("queue-strip")!.querySelectorAll<HTMLElement>(".aq-zt-szalag-csik > span")];
    expect(darabok.map((d) => d.getAttribute("data-state"))).toEqual(["past", "now", null]);
    [ossz(0, 2), suly[2]!, ossz(3, 500)].forEach((s, i) => expect(Number(darabok[i]!.style.flexGrow)).toBeCloseTo(s, 3));
    expect(q("queue-strip")!.getAttribute("data-density")).toBe("dense");
    expect(q("queue-strip")!.querySelector(".aq-zt-szalag-szamok")).toBeNull();
    expect(q("queue-strip")!.querySelector(".aq-zt-szalag-hely")!.textContent).toBe("3 / 500");
    const hosszu = q("queue-full-pane")!.querySelectorAll(".aq-zt-ssor");
    expect(hosszu.length).toBeGreaterThan(10);
    expect(hosszu[2]!.getAttribute("data-state")).toBe("now");
    expect([...hosszu].every((s) => s.getAttribute("aria-setsize") === "500")).toBe(true);
    expect(q("queue-full-pane")!.querySelector("h2")!.textContent).toBe("500 szám");
  });

  it("üres sor: szóval jelez, a mentés és az ürítés le van tiltva, szalag nincs", () => {
    render("queue", { queueItems: [], queueCount: 0, queueIndex: -1 });
    expect(q("queue-full-pane")!.textContent).toContain("A sor üres. Indíts el egy albumot, mappát vagy listát.");
    expect(q("btn-queue-save-list")!.getAttribute("aria-disabled")).toBe("true");
    expect(q("btn-queue-full-clear")!.getAttribute("aria-disabled")).toBe("true");
    expect(q("queue-strip")).toBeNull();
  });
});

describe("Rádió", () => {
  const SZOL = { radioItems: ALLOMASOK, radioStatus: { state: "playing", station: "r2", codec: "AAC", bitrate: 128 } };

  it("a jelvény színe a névből adódik, és mindig a kilenc szín egyike", () => {
    for (const a of ALLOMASOK) {
      expect(stationTone(a.name)).toBe(stationTone(a.name));
      expect(stationTone(a.name)).toBeGreaterThanOrEqual(0);
      expect(stationTone(a.name)).toBeLessThan(9);
    }
  });

  it("felső sor: „Új állomás”, és amíg szól a rádió, „Leállítás”; a többi fülön egyik sem áll", () => {
    render("radio", { radioItems: ALLOMASOK });
    expect(q("btn-radio-add")!.closest(".aq-zt-eszkozok")).not.toBeNull();
    expect(q("btn-radio-stop")).toBeNull();
    act(() => usePlayerStore.setState({ radioStatus: SZOL.radioStatus }));
    click(q("btn-radio-stop"));
    expect(utolso("radio_stop")).toBeDefined();
    act(() => usePlayerStore.getState().setLibTab("queue"));
    expect(q("btn-radio-add")).toBeNull();
    expect(q("btn-radio-stop")).toBeNull();
  });

  it("az „Új állomás” a felső sorból nyitja az ablakot; mentéskor radio_add megy ki", () => {
    render("radio", { radioItems: ALLOMASOK });
    expect(document.querySelector(".aq-dialog-popup")).toBeNull();
    click(q("btn-radio-add"));
    const ablak = document.querySelector(".aq-dialog-popup")!;
    expect(ablak.textContent).toContain("Új állomás");
    const mezok = ablak.querySelectorAll("input");
    const ir = (el: HTMLInputElement, v: string) =>
      act(() => {
        Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, v);
        el.dispatchEvent(new Event("input", { bubbles: true }));
      });
    ir(mezok[0]!, "Régi Lemezek");
    ir(mezok[1]!, "https://regilemezek.example/78.mp3");
    click(gomb(ablak, "Mentés"));
    expect(utolso("radio_add")).toMatchObject({ name: "Régi Lemezek", url: "https://regilemezek.example/78.mp3" });
    expect(document.querySelector(".aq-dialog-popup")).toBeNull();
  });

  it("csempék: jelvény (dísz), sorszám, név, cím, indító gomb; a szóló csempe kiemelt, rajta az állapot és az adás adatai", () => {
    render("radio", SZOL);
    const nezet = q("radio-pane")!;
    const csempe = q("radio-row-r2")!;
    expect(csempe.getAttribute("data-on")).toBe("true");
    expect(q("radio-row-r1")!.getAttribute("data-on")).toBeNull();
    expect(csempe.querySelector(".aq-zt-jelveny")!.getAttribute("aria-hidden")).toBe("true");
    expect(csempe.querySelector(".aq-zt-jelveny")!.getAttribute("data-jel")).toBe("DJ");
    expect(csempe.textContent).toBe("SzólAAC · 128 kbps2Délibáb Jazzhttps://delibab.example/jazz.aac");
    // nézetenként egy telt gomb: a szóló állomás leállítója
    expect(nezet.querySelectorAll(".aq-btn-primary")).toHaveLength(1);
    expect(q("radio-play-r2")!.classList.contains("aq-btn-primary")).toBe(true);
    expect(q("radio-play-r2")!.getAttribute("aria-label")).toBe("Leállítás");
    expect(q("radio-play-r1")!.getAttribute("aria-label")).toBe("Lejátszás");
    click(q("radio-play-r1"));
    expect(utolso("radio_play")).toMatchObject({ id: "r1" });
    click(q("radio-play-r2"));
    expect(utolso("radio_stop")).toBeDefined();
    // a rádió megjegyzése a fal alján áll
    expect(nezet.querySelector(".aq-zt-labjegyzet")!.textContent).toContain("A rádió a beépített lejátszón szól");
  });

  it("FLAC-adás: a csempén csak a kodek áll, a szerver félrevezető bitrátája nem", () => {
    render("radio", { radioItems: ALLOMASOK, radioStatus: { state: "playing", station: "r2", codec: "flac", bitrate: 128 } });
    const szoveg = q("radio-row-r2")!.textContent!;
    expect(szoveg.toLowerCase()).toContain("flac");
    expect(szoveg).not.toContain("kbps");
    expect(szoveg).not.toContain("128");
  });

  it("hiba: a csempén szóval áll, mi történt", () => {
    render("radio", { radioItems: ALLOMASOK, radioStatus: { state: "error", station: "r1", error: "dns" } });
    const jelzo = q("radio-row-r1")!.querySelector(".aq-zt-jelzo")!;
    expect(jelzo.getAttribute("data-state")).toBe("error");
    expect(jelzo.textContent).toBe("Hiba: A szerver neve nem található.");
    expect(q("radio-row-r1")!.getAttribute("data-on")).toBeNull();
  });

  it("a csempe „Továbbiak” menüje: Feljebb, Lejjebb, Cím módosítása, Törlés – a motor üzeneteivel", () => {
    render("radio", { radioItems: ALLOMASOK });
    const nyit = (id: string) => click(q(`radio-row-${id}`)!.querySelector('button[aria-label="Továbbiak"]'));
    nyit("r2");
    expect(Array.from(document.querySelectorAll("[role=menuitem]")).map((m) => m.textContent?.trim())).toEqual([
      "Feljebb",
      "Lejjebb",
      "Cím módosítása",
      "Törlés",
    ]);
    click(menupont("Feljebb"));
    expect(utolso("radio_move")).toMatchObject({ from: 1, to: 0 });
    nyit("r2");
    click(menupont("Lejjebb"));
    expect(utolso("radio_move")).toMatchObject({ from: 1, to: 2 });
    // az első állomás nem mehet feljebb, az utolsó lejjebb
    nyit("r1");
    expect(menupont("Feljebb")!.getAttribute("aria-disabled")).toBe("true");
    click(menupont("Cím módosítása"));
    const ablak = document.querySelector(".aq-dialog-popup")!;
    expect((ablak.querySelectorAll("input")[0] as HTMLInputElement).value).toBe("Tölgyfa Rádió");
    click(gomb(ablak, "Mentés"));
    expect(utolso("radio_update")).toMatchObject({ id: "r1" });
  });

  it("állomáskereső kártya: kikapcsolva csak a bekapcsoló gomb; bekapcsolva mező, találatok, alul a kikapcsolás", () => {
    render("radio", { radioItems: ALLOMASOK });
    const kartya = () => q("radio-pane")!.querySelector(".aq-zt-rkereso")!;
    expect(q("radio-catalog-search")).toBeNull();
    expect(q("btn-radio-catalog-toggle")!.textContent).toBe("Állomáskereső bekapcsolása");
    expect(kartya().contains(q("btn-radio-catalog-toggle"))).toBe(true);
    // bekapcsolni csak a hozzájárulás után lehet
    click(q("btn-radio-catalog-toggle"));
    expect(sent.filter((m) => m.type === "radio_catalog")).toEqual([]);
    expect(document.querySelector("[role=alertdialog]")!.textContent).toContain("radio-browser.info");

    act(() =>
      usePlayerStore.setState({
        radioCatalog: true,
        radioSearchResults: [{ name: "Jazz a Parton", url: "https://jazzaparton.example/elo", codec: "MP3", bitrate: 128, country: "HU" }],
      })
    );
    expect(q("radio-catalog-search")).not.toBeNull();
    expect(q("btn-radio-catalog-toggle")!.textContent).toBe("Kereső kikapcsolása");
    expect(kartya().contains(q("btn-radio-catalog-toggle"))).toBe(true);
    click(q("btn-radio-catalog-toggle"));
    expect(utolso("radio_catalog")).toMatchObject({ on: false });
  });

  it("a keresési találatok listájában is csak a veszteséges adásnál áll bitráta", () => {
    render("radio", {
      radioItems: ALLOMASOK,
      radioCatalog: true,
      radioSearchedQ: "jazz",
      radioSearchResults: [
        { name: "Jazz a Parton", url: "https://jazzaparton.example/elo", codec: "MP3", bitrate: 128, country: "HU" },
        { name: "Jávorfa FM", url: "https://javorfa.example/elo", codec: "FLAC", bitrate: 1411, country: "HU" },
      ],
    });
    const adatok = [...q("radio-catalog-search")!.querySelectorAll(".aq-zt-talalat small")].map((x) => x.textContent);
    expect(adatok).toEqual(["MP3 · 128 kbps · HU", "FLAC · HU"]);
  });

  describe("gépelés közbeni állomáskeresés", () => {
    const mezo = () => q("radio-catalog-search")!.querySelector("input")!;
    const ir = (szoveg: string) =>
      act(() => {
        Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(mezo(), szoveg);
        mezo().dispatchEvent(new Event("input", { bubbles: true }));
      });
    const var_ = (ms: number) => act(() => void vi.advanceTimersByTime(ms));
    const keresesek = () => sent.filter((m) => m.type === "radio_search");
    const valasz = (items: object[], req = utolso("radio_search")!.req) =>
      act(() => usePlayerStore.getState().ingestServerMessage({ type: "radio_search", req, items } as never));
    const kint = () => q("radio-catalog-search")!.textContent ?? "";
    const JAZZ = { name: "Jazz a Parton", url: "https://jazzaparton.example/elo" };
    const JAVA = { name: "Jávorfa FM", url: "https://javorfa.example/elo" };

    beforeEach(() => {
      vi.useFakeTimers();
      render("radio", { radioItems: [], radioCatalog: true });
    });
    afterEach(() => vi.useRealTimers());

    it("két betűtől, rövid szünet után magától keres; egy betűre és minden leütésre nem", () => {
      ir("j");
      var_(2000);
      expect(keresesek()).toHaveLength(0);
      ir("ja");
      var_(200);
      ir("jaz");
      var_(200);
      expect(keresesek()).toHaveLength(0);
      var_(300);
      expect(keresesek().map((m) => m.q)).toEqual(["jaz"]);
      valasz([JAZZ]);
      expect(kint()).toContain("Jazz a Parton");
      var_(5000);
      expect(keresesek()).toHaveLength(1);
    });

    it("válaszra várva nem indít újat; a válasz után a mező akkori szövegére keres, a régi lista addig látszik", () => {
      ir("ja");
      var_(500);
      ir("jaz");
      var_(500);
      ir("jazz");
      var_(500);
      expect(keresesek().map((m) => m.q)).toEqual(["ja"]);
      valasz([JAZZ, JAVA]);
      var_(500);
      expect(keresesek().map((m) => m.q)).toEqual(["ja", "jazz"]);
      expect(kint()).toContain("Találatok: „ja”");
      expect(kint()).toContain("Jávorfa FM");
      valasz([JAZZ]);
      expect(kint()).toContain("Találatok: „jazz”");
      expect(kint()).not.toContain("Jávorfa FM");
    });

    it("a mező kiürítése eltünteti a találatokat, és a későn érkező válasz sem hozza vissza", () => {
      ir("ja");
      var_(500);
      const req = utolso("radio_search")!.req;
      ir("");
      valasz([JAZZ], req);
      expect(kint()).not.toContain("Jazz a Parton");
      expect(usePlayerStore.getState().radioSearching).toBe(false);
    });

    it("elmaradó válasznál nem ragad be: hibát ír ki, és újra lehet keresni", () => {
      ir("ja");
      var_(500);
      var_(20000);
      expect(kint()).toContain("A szerver nem válaszolt időben.");
      ir("jaz");
      var_(500);
      expect(keresesek().map((m) => m.q)).toEqual(["ja", "jaz"]);
    });

    it("kikapcsolt katalógusnál gépelésre sem megy ki semmi", () => {
      ir("jazz");
      act(() => usePlayerStore.setState({ radioCatalog: false }));
      var_(2000);
      expect(keresesek()).toHaveLength(0);
    });
  });

  it("állomás nélkül: szóval jelez, és ott a telt „Új állomás”, amely az ablakot nyitja", () => {
    render("radio", { radioItems: [] });
    const fal = q("radio-pane")!.querySelector(".aq-zt-rfal")!;
    expect(fal.textContent).toContain("Még nincs állomás.");
    const uj = gomb(fal, "Új állomás")!;
    expect(uj.classList.contains("aq-btn-primary")).toBe(true);
    expect(q("btn-radio-add")!.classList.contains("aq-btn-primary")).toBe(false);
    click(uj);
    expect(document.querySelector(".aq-dialog-popup")!.textContent).toContain("Az állomás neve");
  });
});
