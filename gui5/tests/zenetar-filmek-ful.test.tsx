// Zenetár → Filmek (elfogadott rajz: filmek-listak-580, 2026-12-30): Polcok, Lista, Mappák szerint; a `library_films`
// lapozása, sorozatok, folytatás, keresés, közös menü és kijelölés.
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { dropFilmPaging, episodeName, FILMS_CAP, FILMS_TIMEOUT_MS, useFilmStore, type LibraryFilm } from "@/store/filmStore";
import { clearSelection, PLAYLIST_EDIT_CAP } from "@/store/libraryTargets";
import { usePlayerStore } from "@/store/playerStore";
import { buildLibraryViewSlots } from "@/views/LibraryView";
import { AqulifyWsClient } from "@/ws/client";
import * as session from "@/ws/session";
import { loadI18nAndRo } from "./measureHarness";

const INITIAL = usePlayerStore.getState();
const FILMS0 = useFilmStore.getState();
const sent: Array<Record<string, unknown>> = [];
let host: HTMLDivElement;
let root: Root;
const all = (s: string, scope: ParentNode = document) => [...scope.querySelectorAll<HTMLElement>(s)];
const q = (id: string) => document.querySelector<HTMLElement>(`[data-testid="${id}"]`);
const titles = (id: string) => all(`[data-testid="${id}"] > b`).map((e) => e.textContent);
const items = () => all('[role="menuitem"]').map((m) => m.querySelector(".truncate")!.textContent);
const item = (label: string) => all('[role="menuitem"]').find((m) => m.querySelector(".truncate")?.textContent === label);
const settle = () => act(async () => { await new Promise((r) => setTimeout(r, 30)); });
const click = async (el: Element | null | undefined, init: MouseEventInit = {}) => {
  expect(el ?? null).not.toBeNull();
  act(() => { el!.dispatchEvent(new MouseEvent("click", { bubbles: true, cancelable: true, detail: 1, ...init })); });
  await settle();
};
const rightClick = async (el: Element) => {
  act(() => { el.dispatchEvent(new MouseEvent("contextmenu", { bubbles: true, cancelable: true, button: 2, clientX: 40, clientY: 50 })); });
  await settle();
};
const engine = (m: Record<string, unknown>) => act(() => usePlayerStore.getState().ingestServerMessage(m as never));

const film = (id: string, title: string, x: Partial<LibraryFilm> = {}): LibraryFilm => ({ id, title, folder: "esti", added: 0, duration: 3600, position: 0, watched: false, ...x });
const part = (season: number, episode: number, x: Partial<LibraryFilm> = {}) =>
  film(`v_r${season}${episode}`, `Kitalált rév S0${season}E0${episode}${episode === 2 ? " – Két lámpa" : ""}`, { folder: `e${season}`, series: "s1", season, episode, ...x });
const ANSWER = {
  type: "library_films", rev: 4, offset: 0, total: 8,
  items: [
    film("v_b", "Hídépítők", { added: 200, position: 900, recent: 2 }), film("v_a", "A malom", { added: 100 }), film("v_c", "Fenyves", { added: 300, watched: true }),
    // a motor sorrendje a mappáké; a részeket az évad és a sorszám rendezi
    part(2, 1), part(1, 3), part(1, 1, { watched: true }), part(1, 2, { position: 600, recent: 1 }), part(2, 2)],
  folders: [{ id: "esti", name: "Esti filmek", parent: "f" }, { id: "f", name: "Filmek" }, { id: "e1", name: "1. évad", parent: "rev" }, { id: "e2", name: "2. évad", parent: "rev" }, { id: "rev", name: "Kitalált rév", parent: "f" }],
  series: [{ id: "s1", name: "Kitalált rév", folder: "rev", count: 5, watched: 1, next: "v_r12", seasons: [{ season: 1, count: 3 }, { season: 2, count: 2 }] }],
};
const RESZEK = ["v_r11", "v_r12", "v_r13", "v_r21", "v_r22"];
const playSeries = (start: string, x = {}) => ({ type: "queue_play", sources: [{ source: "videos", ids: RESZEK }], start, ...x });

function render() {
  usePlayerStore.setState({ libTab: "films", playlists: [{ id: "p1", name: "Péntek este", count: 2 }], libraryInfo: { ...INITIAL.libraryInfo, videos: 8, films: 1, rev: 1 } } as never);
  const s = buildLibraryViewSlots();
  act(() => root.render(<>{s.toolbar}{s.stage}</>));
}
const open = () => { render(); engine(ANSWER); sent.length = 0; };
const mode = async (m: string) => { await click(q(`btn-films-view-${m}`)); };

beforeAll(() => loadI18nAndRo());
beforeEach(() => {
  localStorage.clear();
  sent.length = 0;
  dropFilmPaging();
  vi.spyOn(session, "sendEngineMessage").mockImplementation((m) => { sent.push(m as unknown as Record<string, unknown>); return true; });
  usePlayerStore.setState(INITIAL, true);
  useFilmStore.setState({ ...FILMS0, mode: "shelves", sort: "name" }, true);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "library" });
  useDspStore.setState({ caps: [FILMS_CAP, PLAYLIST_EDIT_CAP] });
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

describe("a filmlista kérése", () => {
  it("lapokban jön, egyszerre cserélődik; ha lapozás közben változott a tár, elölről kezdi", () => {
    render();
    const ask = (offset: number) => ({ type: "library_films", offset, limit: 2000 });
    expect(sent).toEqual([ask(0)]);
    expect(q("films-pane")!.textContent).toBe("Betöltés...");
    engine({ ...ANSWER, items: ANSWER.items.slice(0, 3) });
    expect(sent.at(-1)).toEqual(ask(3));
    expect(useFilmStore.getState().films).toHaveLength(0);
    engine({ type: "library_films", rev: 5, offset: 3, total: 8, items: ANSWER.items.slice(3) });
    expect(sent.at(-1)).toEqual(ask(0));
    engine({ ...ANSWER, rev: 5, items: ANSWER.items.slice(0, 3) });
    engine({ type: "library_films", rev: 5, offset: 3, total: 8, items: ANSWER.items.slice(3) });
    expect(useFilmStore.getState().films).toHaveLength(8);
    expect(sent).toHaveLength(4);
  });

  it("a motor számlálójára újrakéri; a kérés közben érkező változás után még egyszer, a régi lista addig látszik", () => {
    open();
    const changed = (films: number) => engine({ type: "status", library: { rev: 1, films } });
    changed(2);
    changed(3);
    changed(3);
    const asks = () => sent.filter((m) => m.type === "library_films").length;
    expect(asks()).toBe(1);
    expect(titles("films-film")).toHaveLength(3);
    engine(ANSWER);
    expect(asks()).toBe(2);
    engine(ANSWER);
    expect(asks()).toBe(2);
  });

  it("filmlistát nem adó motornál nincs Filmek fül, és helyette a Mappák nyílik", () => {
    useDspStore.setState({ caps: [] });
    render();
    expect(q("lib-subtab-films")).toBeNull();
    expect(q("folders-pane")).not.toBeNull();
    expect(q("lib-subtab-folders")!.getAttribute("aria-selected")).toBe("true");
    expect(sent.some((m) => m.type === "library_films")).toBe(false);
  });
});

describe("ha a filmlista nem jön meg", () => {
  it("elutasításnál és válasz nélkül is érthető szöveg és „Újra” gomb áll a Betöltés helyén", async () => {
    render();
    engine({ type: "library_error", error: "remote" });
    expect(q("films-error")!.textContent).toBe("Ez a művelet távolról nem engedélyezett.Újra");
    expect(usePlayerStore.getState().libraryError).toBe(INITIAL.libraryError);
    sent.length = 0;
    vi.useFakeTimers();
    try {
      act(() => { q("films-error")!.querySelector("button")!.click(); });
      expect(sent).toEqual([{ type: "library_films", offset: 0, limit: 2000 }]);
      expect(q("films-pane")!.textContent).toBe("Betöltés...");
      act(() => { vi.advanceTimersByTime(FILMS_TIMEOUT_MS + 1); });
    } finally {
      vi.useRealTimers();
    }
    expect(q("films-error")!.textContent).toContain("nem tölthető be");
    // a később mégis megérkező, már nem várt válasz nem zavar; az újabb kérés rendben lefut
    engine(ANSWER);
    expect(q("films-error")).not.toBeNull();
    await click(q("films-error")!.querySelector("button"));
    engine(ANSWER);
    expect(titles("films-film")).toHaveLength(3);
  });

  it("a már látszó lista hibás frissítésnél is megmarad", () => {
    open();
    act(() => useFilmStore.getState().load());
    engine({ type: "library_error", error: "remote" });
    expect(q("films-error")).toBeNull();
    expect(titles("films-film")).toHaveLength(3);
  });
});

describe("kapcsolat és gépváltás (a valódi session-összekötéssel)", () => {
  let phase: (p: string) => void;
  beforeEach(() => {
    vi.spyOn(AqulifyWsClient.prototype, "start").mockImplementation(function (this: AqulifyWsClient) {
      phase = (p) => act(() => (this as unknown as { onPhaseChange: (p: string, port: number) => void }).onPhaseChange(p, 47899));
    });
    vi.spyOn(AqulifyWsClient.prototype, "send").mockReturnValue(true as never);
    vi.spyOn(AqulifyWsClient.prototype, "setTarget").mockImplementation(() => {});
    session.startEngineSession();
  });
  afterEach(() => { act(() => session.stopEngineSession()); });

  it("lapozás közben, másik fülön megszakadt kapcsolat után a fül újra betölt", () => {
    render();
    engine({ ...ANSWER, items: ANSWER.items.slice(0, 3) });   // a második lapra vár
    act(() => usePlayerStore.setState({ libTab: "queue" }));
    phase("disconnected");
    phase("connected");
    sent.length = 0;
    act(() => usePlayerStore.setState({ libTab: "films" }));
    expect(sent).toContainEqual({ type: "library_films", offset: 0, limit: 2000 });
    engine(ANSWER);
    expect(titles("films-film")).toHaveLength(3);
  });

  it("másik gépre váltva az előző gép filmcímei azonnal eltűnnek", () => {
    open();
    act(() => session.changeTargetAndReconnect("masik"));
    expect(useFilmStore.getState().films).toEqual([]);
    expect(host.textContent).not.toContain("Hídépítők");
  });
});

describe("Polcok", () => {
  it("Folytatás a legutóbbival elöl, a sorozatok összefogva, a filmek közt nincs sorozatrész", () => {
    open();
    expect(q("lib-count-films")!.textContent).toBe("8");
    expect(titles("films-going")).toEqual(["Kitalált rév", "Hídépítők"]);
    expect(q("films-going")!.textContent).toContain("1. évad 2. rész · Hátravan 50 perc");
    expect(titles("films-series")).toEqual(["Kitalált rév"]);
    expect(q("films-series")!.textContent).toContain("2 évad · 5 rész");
    expect(q("films-series")!.textContent).toContain("Következik: 1. évad 2. rész");
    expect(titles("films-film")).toEqual(["A malom", "Fenyves", "Hídépítők"]);
    expect(all('[data-testid="films-film"]')[1]!.textContent).toContain("megnézve");
  });

  it("kattintásra a film indul, onnan, ahol abbamaradt; a sorozat része a többi résszel együtt, attól a résztől", async () => {
    open();
    await click(all('[data-testid="films-film"]')[0]);
    expect(sent.at(-1)).toEqual({ type: "queue_play", source: "videos", ids: ["v_a"] });
    await click(q("films-going"));
    expect(sent.at(-1)).toEqual(playSeries("v_r12"));
  });

  it("sorozatra kattintva a kártyája nyílik: az az évad, ahol tartanak; Folytatás, évadváltás, részek", async () => {
    open();
    await click(q("films-series"));
    expect(sent).toEqual([]);
    const card = q("films-series-card")!;
    expect(q("btn-series-play")!.textContent).toBe("Folytatás: 1. évad 2. rész");
    const rows = () => all(".aq-zt-szam-fo", card).map((e) => e.textContent);
    expect(rows()).toEqual(["11. rész1:00:00 · megnézve", "2Két lámpaHátravan 50 perc", "33. rész1:00:00"]);
    await click(q("btn-series-play"));
    expect(sent.at(-1)).toEqual(playSeries("v_r12"));
    await click(all("button", card).find((b) => b.textContent === "2. évad"));
    expect(rows()).toHaveLength(2);
    await click(all(".aq-zt-szam-fo", card)[1]);
    expect(sent.at(-1)).toEqual(playSeries("v_r22"));
    await click(q("btn-films-back"));
    expect(q("films-series-card")).toBeNull();
  });

  it("végignézett és el nem kezdett sorozat", () => {
    render();
    const base = ANSWER.series[0]!;
    engine({ ...ANSWER, items: ANSWER.items.map((f) => ({ ...f, position: 0 })), series: [{ ...base, watched: 0, next: "v_r11" }] });
    expect(q("films-series")!.textContent).toContain("Még nem kezdted el");
    expect(q("films-going")).toBeNull();
    act(() => useFilmStore.getState().load());
    engine({ ...ANSWER, series: [{ ...base, watched: 5, next: undefined }] });
    expect(q("films-series")!.textContent).toContain("Végignézted");
  });

  it("a rendezés és az elrendezés választása megmarad", async () => {
    open();
    const select = q("films-sort") as HTMLSelectElement;
    act(() => { select.value = "added"; select.dispatchEvent(new Event("change", { bubbles: true })); });
    expect(titles("films-film")).toEqual(["Fenyves", "Hídépítők", "A malom"]);
    expect(localStorage.getItem("aqulify_lib_films_sort")).toBe("added");
    await mode("list");
    expect(localStorage.getItem("aqulify_lib_films_view")).toBe("list");
  });

  it("a kereső a sorozat nevében és a részek címében is keres", () => {
    open();
    const find = (query: string) => act(() => useFilmStore.getState().setQuery(query));
    find("lámpa");
    expect([titles("films-going"), titles("films-series"), titles("films-film")]).toEqual([["Kitalált rév"], ["Kitalált rév"], []]);
    find("FENY");
    expect([titles("films-series"), titles("films-film")]).toEqual([[], ["Fenyves"]]);
    find("nincs ilyen");
    expect(q("films-pane")!.textContent).toBe("Nincs ilyen című film vagy sorozat.");
  });
});

describe("Lista és Mappák szerint", () => {
  it("Lista: balra minden, jobbra a kiválasztott; alapból az, ahol legutóbb tartottak", async () => {
    open();
    await mode("list");
    const detail = () => q("films-detail")!;
    expect(detail().querySelector("h2")!.textContent).toBe("Kitalált rév");
    expect(detail().textContent).toContain("1. évad 2. rész: Két lámpa");
    expect(all('[data-testid="films-episode"] > b').map((e) => e.textContent)).toEqual(["1. rész", "2. Két lámpa", "3. rész"]);
    expect(all(".aq-zt-fsor[data-selected]")).toHaveLength(1);
    await click(all(".aq-zt-fsor > button.aq-zt-lsor-fo").find((b) => b.textContent!.startsWith("Hídépítők")));
    expect(detail().querySelector("h2")!.textContent).toBe("Hídépítők");
    expect(sent).toEqual([]);
    await click(q("btn-film-play"));
    expect(sent.at(-1)).toEqual({ type: "queue_play", source: "videos", ids: ["v_b"] });
  });

  it("Lista: az alapból nyitott sorozat részei is kijelölhetők, és kijelölve maradnak", async () => {
    open();
    await mode("list");
    await click(all('[data-testid="films-episode"]')[0], { ctrlKey: true });
    await click(all('[data-testid="films-episode"]')[2], { ctrlKey: true });
    expect(q("selection-bar")!.textContent).toContain("2 kijelölve");
    await click(all("button", q("selection-bar")!).find((b) => b.textContent === "A sor végére"));
    expect(sent.at(-1)).toEqual({ type: "queue_add", next: false, sources: [{ source: "videos", ids: ["v_r11", "v_r13"] }] });
  });

  it("Mappák szerint: mappánként egy csoport a teljes útjával; a Lejátszás csak az ottani filmeké", async () => {
    open();
    await mode("folders");
    expect(all(".aq-zt-fut").map((h) => [...h.querySelectorAll("em, em + span, em ~ span:not(.aq-zt-resz-jobb)")].map((x) => x.textContent).filter((x, i, a) => a.indexOf(x) === i).join("/")))
      .toEqual(["Filmek/Esti filmek", "Filmek/Kitalált rév/2. évad", "Filmek/Kitalált rév/1. évad"]);
    await click(all("button", all(".aq-zt-fut")[1]!).find((b) => b.textContent === "Lejátszás"));
    expect(sent.at(-1)).toEqual({ type: "queue_play", sources: [{ source: "videos", ids: ["v_r21", "v_r22"] }] });
  });
});

describe("menü és kijelölés", () => {
  it("félbehagyott film: folytatás, elölről, sor, lista; el nem kezdettnél csak Lejátszás", async () => {
    open();
    await rightClick(all('[data-testid="films-film"]')[2]!);
    expect(items()).toEqual(["Folytatás · 15:00", "Elölről", "Következőként", "A sor végére", "Listához adás", "Megnézettnek jelölés", "Kijelölés"]);
    await click(item("Elölről"));
    expect(sent.at(-1)).toEqual({ type: "queue_play", sources: [{ source: "videos", ids: ["v_b"] }], start: "v_b", fromStart: true });
    await rightClick(all('[data-testid="films-film"]')[0]!);
    expect(items().slice(0, 2)).toEqual(["Lejátszás", "Következőként"]);
  });

  it("sorozat: a menüje az összes részre hat, sorban", async () => {
    open();
    await rightClick(q("films-series")!);
    expect(items()[0]).toBe("Folytatás: 1. évad 2. rész");
    await click(item("Listához adás"));
    await click(item("Péntek este"));
    expect(sent.at(-1)).toEqual({ type: "playlist_add", id: "p1", sources: [{ source: "videos", ids: RESZEK }], brief: true });
    await rightClick(q("films-series")!);
    await click(item("Elölről"));
    expect(sent.at(-1)).toEqual(playSeries("v_r11", { fromStart: true }));
  });

  it("megnézettnek jelölés és levétele: filmre, részben megnézett sorozatra és kijelölésre", async () => {
    open();
    const pick = async (el: Element, label: string) => { await rightClick(el); await click(item(label)); };
    const films = () => all('[data-testid="films-film"]');
    await pick(films()[0]!, "Megnézettnek jelölés");
    expect(sent.at(-1)).toEqual({ type: "library_films_watched", ids: ["v_a"], on: true });
    await rightClick(films()[1]!);
    expect(items()).toContain("Még nem láttam");
    expect(items()).not.toContain("Megnézettnek jelölés");
    await click(item("Még nem láttam"));
    expect(sent.at(-1)).toEqual({ type: "library_films_watched", ids: ["v_c"], on: false });
    // sorozat: csak azok a részek, amelyekre a jelölés változást hoz
    await pick(q("films-series")!, "Megnézettnek jelölés");
    expect(sent.at(-1)).toEqual({ type: "library_films_watched", ids: ["v_r12", "v_r13", "v_r21", "v_r22"], on: true });
    await pick(q("films-series")!, "Még nem láttam");
    expect(sent.at(-1)).toEqual({ type: "library_films_watched", ids: ["v_r11"], on: false });
    await click(films()[0], { ctrlKey: true });
    await click(films()[2]);
    await pick(films()[2]!, "Megnézettnek jelölés");
    expect(sent.at(-1)).toEqual({ type: "library_films_watched", ids: ["v_b", "v_a"], on: true });
  });

  it("a két polcon is látszó film egyszer számít; sorozat és film együtt is kijelölhető", async () => {
    open();
    await click(all('[data-testid="films-going"]')[1], { ctrlKey: true });
    expect(all(".aq-zt-fkartya[data-picked]")).toHaveLength(2);
    expect(q("selection-bar")!.textContent).toContain("1 kijelölve");
    await click(q("films-series"));
    expect(q("films-series-card")).toBeNull();
    await click(all("button", q("selection-bar")!).find((b) => b.textContent === "A sor végére"));
    expect(sent.at(-1)).toEqual({ type: "queue_add", next: false, sources: [{ source: "videos", ids: ["v_b", ...RESZEK] }] });
  });
});

it("a rész saját címe a fájlnévből, a sorozat neve és a sorszám nélkül", () => {
  const cases: Array<[string, string, string]> = [
    ["Kitalált rév S01E05 – A fagyott kötél", "Kitalált rév", "A fagyott kötél"], ["Kitalalt.rev.1x05.A.fagyott.kotel", "Kitalalt rev", "A fagyott kotel"],
    ["Kitalált rév 05", "Kitalált rév", ""], ["Kitalált rév - 5 - 1999 nyara", "Kitalált rév", "1999 nyara"], ["A megérkezés", "Kitalált rév", "A megérkezés"],
    ["Révkalauz 3", "Rév", "Révkalauz 3"], ["Kitalált rév 1080p", "Kitalált rév", "1080p"]];
  for (const [title, series, own] of cases) expect(episodeName(title, series), title).toBe(own);
});
