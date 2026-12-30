// A Zenetár hosszú listái (Sor, megnyitott lista, mappa számai): 200 sor fölött csak a látható sorok épülnek fel. A
// jsdom nem számol elrendezést, ezért a görgető és a belső doboz helyét a teszt adja meg; a többi a valódi komponens.
import { readFileSync } from "node:fs";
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
import { rowLayout, WINDOW_LIMIT } from "@/views/library/LongList";
import { loadI18nAndRo } from "./measureHarness";

const INITIAL = usePlayerStore.getState();
const FENT = 100; // a görgető teteje az ablakban
const MAGAS = 600; // a görgető magassága
let container: HTMLDivElement;
let root: Root;
let stilus: HTMLStyleElement;
const eredetiRect = HTMLElement.prototype.getBoundingClientRect;
const eredetiInto = HTMLElement.prototype.scrollIntoView;

const szamok = (n: number): QueueItem[] =>
  Array.from({ length: n }, (_, i) => ({ id: `s${i}`, title: `Szám ${i + 1}`, artist: "Kitalált Trió", duration: 100 + (i % 7) }));
const gorgeto = () => container.querySelector<HTMLElement>(".aq-zt-hosszu")!;
const sorok = () => [...gorgeto().querySelectorAll<HTMLElement>("[data-sor]")];
const szam = (el: Element) => Number(el.getAttribute("data-sor"));
const sor = (i: number) => gorgeto().querySelector<HTMLElement>(`[data-sor="${i}"]`);
const muv = (i: number, m: string) => sor(i)!.querySelector<HTMLButtonElement>(`[data-muv="${m}"]`)!;
const gorget = (y: number) =>
  act(() => {
    gorgeto().scrollTop = y;
    gorgeto().dispatchEvent(new Event("scroll"));
  });
/** A látható rész sorai a felépített sorok számított helyéből. */
const lathato = () => {
  const y = gorgeto().scrollTop;
  return sorok()
    .filter((s) => parseFloat(s.style.top) < y + MAGAS && parseFloat(s.style.top) + parseFloat(s.style.height) > y)
    .map(szam);
};

function render(tab: LibrarySubTab, player: object) {
  usePlayerStore.setState({ libTab: tab, ...player } as never);
  act(() => root.render(<>{buildLibraryViewSlots().stage}</>));
  sent.length = 0;
}

beforeAll(() => loadI18nAndRo());

beforeEach(() => {
  localStorage.clear();
  sent.length = 0;
  usePlayerStore.setState(INITIAL, true);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "library" });
  stilus = document.createElement("style");
  stilus.textContent = ".aq-zt-slista, .aq-zt-tabla, .aq-zt-fal { overflow-y: auto }";
  document.head.appendChild(stilus);
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);

  HTMLElement.prototype.getBoundingClientRect = function (this: HTMLElement) {
    const doboz = (top: number, h: number) => ({ top, bottom: top + h, left: 0, right: 900, width: 900, height: h, x: 0, y: top }) as DOMRect;
    if (this.matches(".aq-zt-slista, .aq-zt-tabla, .aq-zt-fal")) return doboz(FENT, MAGAS);
    const lista = this.parentElement;
    if (lista?.matches(".aq-zt-hosszu") && !this.hasAttribute("data-sor")) {
      const g = lista.closest<HTMLElement>(".aq-zt-slista, .aq-zt-tabla, .aq-zt-fal")!;
      return doboz(FENT - g.scrollTop, parseFloat(this.style.height));
    }
    return eredetiRect.call(this);
  };
  HTMLElement.prototype.scrollIntoView = function (this: HTMLElement) {
    const g = this.closest<HTMLElement>(".aq-zt-hosszu")!;
    const teljes = parseFloat((g.firstElementChild as HTMLElement).style.height);
    const kozep = parseFloat(this.style.top) + parseFloat(this.style.height) / 2;
    g.scrollTop = Math.max(0, Math.min(teljes - MAGAS, kozep - MAGAS / 2));
    g.dispatchEvent(new Event("scroll"));
  };
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
  stilus.remove();
  HTMLElement.prototype.getBoundingClientRect = eredetiRect;
  HTMLElement.prototype.scrollIntoView = eredetiInto;
});

describe("a sorok helye", () => {
  it("minden sor pontosan az előző után áll, a magasabb szóló sorral együtt; az `at` ennek a fordítottja", () => {
    for (const tall of [null, 0, 7, 19].map((i) => (i === null ? null : { index: i, height: 72, margin: 4 }))) {
      const l = rowLayout(20, 42, tall);
      let y = 0;
      for (let i = 0; i < 20; i++) {
        const m = tall?.index === i ? 4 : 0;
        expect(l.top(i)).toBe(y + m);
        expect(l.at(l.top(i))).toBe(i);
        expect(l.at(l.top(i) + l.height(i) - 1)).toBe(i);
        y += l.height(i) + 2 * m + 1;
      }
      expect(l.total).toBe(y - 1);
    }
    expect(rowLayout(5, 42).at(-50)).toBe(0);
    expect(rowLayout(5, 42).at(9999)).toBe(4);
  });

  it("CSS-szerződés: a számítás magasságai megegyeznek a rövid listák stílusával", () => {
    const css = readFileSync("src/styles/views/zenetar.css", "utf8").replace(/\r\n/g, "\n");
    const szabaly = (s: string) => css.slice(css.indexOf(`\n${s} {`)).split("}")[0]!;
    expect(szabaly(".aq-zt-szam-nagy > .aq-zt-szam-fo")).toMatch(/min-height: 42px/);
    expect(css).toMatch(/\.aq-zt-tsor > \.aq-zt-szam-fo \{\n {2}min-height: 40px/);
    expect(szabaly('.aq-zt-ssor[data-state="now"]:focus-within')).toMatch(/min-height: 72px;\n {2}margin: 4px 0/);
    for (const l of [".aq-zt-slista", ".aq-zt-tabla", ".aq-zt-szamlista"]) expect(szabaly(l)).toMatch(/gap: 1px/);
  });
});

describe("Sor", () => {
  it("a határig minden sor felépül, a CSS szerinti elrendezésben; fölötte csak a láthatók és a ráhagyás", () => {
    render("queue", { queueItems: szamok(WINDOW_LIMIT), queueCount: WINDOW_LIMIT, queueIndex: 3 });
    expect(sorok()).toHaveLength(WINDOW_LIMIT);
    expect(sorok()[5]!.style.position).toBe("");

    act(() => usePlayerStore.setState({ queueItems: szamok(10000), queueCount: 10000, queueIndex: 3 }));
    expect(sorok().length).toBeLessThan(60);
    // a görgetősáv a teljes sornak felel meg
    expect((gorgeto().firstElementChild as HTMLElement).style.height).toBe(`${10000 * 43 - 1 + 38}px`);
  });

  it.each([0, 5000, 9999])("megnyitáskor a szóló szám sora látszik (%i. index), a számított helyén", (idx) => {
    render("queue", { queueItems: szamok(10000), queueCount: 10000, queueIndex: idx });
    const most = gorgeto().querySelector<HTMLElement>('[data-state="now"]')!;
    expect(szam(most)).toBe(idx);
    expect(parseFloat(most.style.top)).toBe(idx * 43 + 4);
    expect(lathato()).toContain(idx);
    // körülötte hézag nélkül állnak a sorok: a látható rész minden sora felépült
    const l = lathato();
    expect(l).toEqual(Array.from({ length: l.length }, (_, i) => l[0]! + i));
    expect(l.length).toBeGreaterThanOrEqual(12);
  });

  it("görgetéskor a helyes sorok jelennek meg; a szóló sor felépítve marad", () => {
    render("queue", { queueItems: szamok(10000), queueCount: 10000, queueIndex: 2 });
    gorget(43 * 7000 + 38);
    expect(lathato()[0]).toBe(7000);
    expect(sor(7000)!.textContent).toContain("Szám 7001");
    expect(sor(2)!.getAttribute("data-state")).toBe("now");
    expect(sorok().length).toBeLessThan(60);
  });

  it("nagy ugráskor csak a látható sorok épülnek fel, megállás után a teljes ráhagyás is", () => {
    vi.useFakeTimers();
    try {
      render("queue", { queueItems: szamok(10000), queueCount: 10000, queueIndex: 0 });
      gorget(43 * 5000);
      const kozben = sorok().length;
      expect(lathato().length).toBeGreaterThanOrEqual(13);
      expect(kozben).toBeLessThanOrEqual(lathato().length + 6);
      act(() => vi.advanceTimersByTime(200));
      expect(sorok().length).toBeGreaterThan(kozben + 8);
    } finally {
      vi.useRealTimers();
    }
  });

  it("képernyőolvasó: lista, a sor száma és a lista hossza minden soron", () => {
    render("queue", { queueItems: szamok(1000), queueCount: 1000, queueIndex: 500 });
    expect(gorgeto().getAttribute("role")).toBe("list");
    for (const s of sorok()) {
      expect(s.getAttribute("role")).toBe("listitem");
      expect(s.getAttribute("aria-posinset")).toBe(String(szam(s) + 1));
      expect(s.getAttribute("aria-setsize")).toBe("1000");
    }
  });

  it("a fókuszban lévő sor és a szomszédai elgörgetés után is megvannak: a Tab onnan lép tovább", () => {
    render("queue", { queueItems: szamok(10000), queueCount: 10000, queueIndex: 0 });
    gorget(43 * 100);
    act(() => muv(101, "down").focus());
    gorget(43 * 9000);
    expect(document.activeElement).toBe(muv(101, "down"));
    expect([sor(100), sor(101), sor(102)].every(Boolean)).toBe(true);
    // a DOM sorrendje a lista sorrendje (a Tab ezt követi)
    const rend = sorok().map(szam);
    expect(rend).toEqual([...rend].sort((a, b) => a - b));
  });

  it("Feljebb / Lejjebb / Eltávolítás a jó sorra megy, és billentyűről a fókusz a számmal, illetve a helyén marad", () => {
    const lista = szamok(1000);
    render("queue", { queueItems: lista, queueCount: 1000, queueIndex: 0 });
    gorget(43 * 600);
    act(() => muv(605, "down").focus());
    act(() => muv(605, "down").click());
    expect(sent.at(-1)).toMatchObject({ type: "queue_move", from: 605, to: 606 });
    const cserelt = [...lista];
    [cserelt[605], cserelt[606]] = [cserelt[606]!, cserelt[605]!];
    act(() => usePlayerStore.setState({ queueItems: cserelt }));
    expect(document.activeElement).toBe(muv(606, "down"));
    expect(sor(606)!.textContent).toContain("Szám 606");

    act(() => muv(606, "remove").click());
    expect(sent.at(-1)).toMatchObject({ type: "queue_remove", index: 606 });
    act(() => usePlayerStore.setState({ queueItems: cserelt.filter((_, i) => i !== 606), queueCount: 999 }));
    expect(document.activeElement).toBe(muv(606, "remove"));
    expect(sor(606)!.getAttribute("aria-setsize")).toBe("999");
  });

  it("a lista szélein a fókusz a sor következő élő gombjára, a végén az utolsó sorra kerül", () => {
    const lista = szamok(300);
    render("queue", { queueItems: lista, queueCount: 300, queueIndex: 150 });
    gorget(0);
    act(() => muv(1, "up").click());
    act(() => usePlayerStore.setState({ queueItems: [lista[1]!, lista[0]!, ...lista.slice(2)] }));
    expect(muv(0, "up").disabled).toBe(true);
    expect(document.activeElement).toBe(muv(0, "down"));
    gorget(43 * 300);
    act(() => muv(299, "remove").click());
    act(() => usePlayerStore.setState({ queueItems: lista.slice(0, 299) }));
    expect(document.activeElement).toBe(muv(298, "remove"));
  });

  it("Ctrl+F-re minden sor felépül (az oldalon belüli keresés csak a meglévő szövegben keres), ugyanott állva", () => {
    render("queue", { queueItems: szamok(400), queueCount: 400, queueIndex: 10 });
    gorget(43 * 200);
    const elotte = sor(205)!.style.top;
    act(() => {
      window.dispatchEvent(new KeyboardEvent("keydown", { key: "f", ctrlKey: true }));
    });
    expect(sorok()).toHaveLength(400);
    expect(gorgeto().textContent).toContain("Szám 387");
    expect(sor(205)!.style.top).toBe(elotte);
    expect(gorgeto().scrollTop).toBe(43 * 200);
  });

  it("időszalag: 10 000 számnál is három darab (elhangzott, szóló, hátralévő), a hosszak összegével", () => {
    const lista = szamok(10000);
    const ossz = (a: number, b: number) => lista.slice(a, b).reduce((s, x) => s + x.duration!, 0);
    const darabok = () => [...container.querySelectorAll<HTMLElement>(".aq-zt-szalag-csik > span")];
    render("queue", { queueItems: lista, queueCount: 10000, queueIndex: 4000 });
    expect(darabok().map((d) => d.getAttribute("data-state"))).toEqual(["past", "now", null]);
    expect(darabok().map((d) => Number(d.style.flexGrow))).toEqual([ossz(0, 4000), lista[4000]!.duration, ossz(4001, 10000)]);
    act(() => usePlayerStore.setState({ queueIndex: 0 }));
    expect(darabok().map((d) => d.getAttribute("data-state"))).toEqual(["now", null]);
    act(() => usePlayerStore.setState({ queueIndex: 9999 }));
    expect(darabok().map((d) => d.getAttribute("data-state"))).toEqual(["past", "now"]);
    act(() => usePlayerStore.setState({ queueIndex: -1 }));
    expect(darabok().map((d) => d.getAttribute("data-state"))).toEqual([null]);
  });
});

describe("Listák és Mappák", () => {
  it("megnyitott lista 5000 számmal: ablakozott, a műveletek a jó indexszel mennek", () => {
    render("lists", { playlists: [{ id: "p1", name: "Hosszú", count: 5000 }], currentPlaylist: { id: "p1", name: "Hosszú", items: szamok(5000) } });
    expect(sorok().length).toBeLessThan(60);
    gorget(41 * 3000);
    expect(lathato()[0]).toBe(3000);
    // a rendezés billentyűről (Alt + nyíl) és a menüből megy; a fókusz a számmal együtt lép
    const fo = (i: number) => sor(i)!.querySelector<HTMLElement>(".aq-zt-szam-fo")!;
    act(() => fo(3003).focus());
    act(() => { fo(3003).dispatchEvent(new KeyboardEvent("keydown", { key: "ArrowUp", altKey: true, bubbles: true, cancelable: true })); });
    expect(sent.at(-1)).toMatchObject({ from: 3003, to: 3002 });
    const uj = szamok(5000);
    [uj[3002], uj[3003]] = [uj[3003]!, uj[3002]!];
    act(() => usePlayerStore.setState({ currentPlaylist: { id: "p1", name: "Hosszú", items: uj } }));
    expect(document.activeElement).toBe(fo(3002));
    act(() => usePlayerStore.setState({ currentPlaylist: { id: "p1", name: "Hosszú", items: szamok(5000) } }));
    act(() => sor(3003)!.querySelector<HTMLElement>(".aq-zt-szam-fo")!.click());
    expect(sent.at(-1)).toMatchObject({ start: "s3003" });
  });

  it("mappa 5000 számmal: a közös görgetőben is a látható sorok épülnek fel", () => {
    render("folders", {
      currentFolder: { id: "f1", name: "Sok", folders: [], tracks: szamok(5000).map((s) => ({ ...s, available: true })) },
      folderTrail: [{ id: "f1", name: "Sok" }],
    });
    expect(sorok().length).toBeLessThan(60);
    const fal = container.querySelector<HTMLElement>(".aq-zt-fal")!;
    act(() => {
      fal.scrollTop = 43 * 2500;
      fal.dispatchEvent(new Event("scroll"));
    });
    expect(sor(2500)!.textContent).toContain("Szám 2501");
    expect(sorok().length).toBeLessThan(60);
  });
});
