// Rádió → „Veszteségmentes” kategória és saját ország gombja: a valódi radioStations.json listával ellenőrzi
// a FLAC-szűrést, a gomb sorrendjét, a svéd/orosz/magyar eseteket, és hogy kikapcsolt keresőnél nincs üres lap.
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, expect, it, vi } from "vitest";
import RECOMMENDED from "@/data/radioStations.json";

const sent: Array<Record<string, unknown>> = [];
vi.mock("@/ws/session", async (orig) => ({
  ...(await orig<typeof import("@/ws/session")>()),
  sendEngineMessage: (m: Record<string, unknown>) => {
    sent.push(m);
    return true;
  },
}));

const hely = vi.hoisted(() => ({ zone: undefined as string | undefined, lang: undefined as string | undefined }));
vi.mock("@/utils/homeCountry", async (orig) => {
  const actual = await orig<typeof import("@/utils/homeCountry")>();
  return {
    ...actual,
    homeCountry: () => actual.countryOf(hely.zone, hely.lang),
  };
});

import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { useRadioBrowse } from "@/store/radioBrowseStore";
import { RadioPane } from "@/views/library/RadioPane";
import { loadI18nAndRo } from "./measureHarness";

const PLAYER = usePlayerStore.getState();
const BROWSE = useRadioBrowse.getState();
const FLAC_STATIONS = RECOMMENDED.filter((s) => s.codec === "FLAC");

let container: HTMLDivElement;
let root: Root;

const q = (id: string) => document.querySelector(`[data-testid="${id}"]`) as HTMLElement | null;
const click = (el: Element | null | undefined) => {
  expect(el ?? null).not.toBeNull();
  act(() => (el as HTMLElement).click());
};
const genreButtons = () => [...document.querySelectorAll<HTMLButtonElement>('[data-testid^="radio-genre-"]')];
const genreIds = () => genreButtons().map((b) => b.dataset.testid!.replace("radio-genre-", ""));
const cards = () => [...document.querySelectorAll<HTMLElement>('[data-testid="radio-card"]')];
const names = () => cards().map((c) => c.querySelector("b")!.textContent!);
const searches = () => sent.filter((m) => m.type === "radio_search");
const wait = (ms: number) => act(() => void vi.advanceTimersByTime(ms));
const choose = (id: string, value: string) =>
  act(() => {
    const el = q(id) as HTMLSelectElement;
    Object.getOwnPropertyDescriptor(HTMLSelectElement.prototype, "value")!.set!.call(el, value);
    el.dispatchEvent(new Event("change", { bubbles: true }));
  });
const type = (value: string) =>
  act(() => {
    const el = q("radio-discover-search") as HTMLInputElement;
    Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, value);
    el.dispatchEvent(new Event("input", { bubbles: true }));
  });

function render(radioCatalog: boolean) {
  usePlayerStore.setState({ radioItems: [], radioCatalog, radioStatus: { browse: true, state: "idle" } } as never);
  act(() => root.render(<RadioPane />));
  sent.length = 0;
}

beforeAll(() => loadI18nAndRo());
beforeEach(() => {
  vi.useFakeTimers();
  localStorage.clear();
  hely.zone = "Europe/Budapest";
  hely.lang = "hu-HU";
  usePlayerStore.setState(PLAYER, true);
  useRadioBrowse.setState(BROWSE, true);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});
afterEach(() => {
  act(() => root.unmount());
  container.remove();
  vi.useRealTimers();
});

it("a Veszteségmentes kategória pontosan a 14 FLAC-adót adja, és a saját műfajuknál is ott maradnak", () => {
  expect(RECOMMENDED).toHaveLength(66);
  expect(FLAC_STATIONS).toHaveLength(14);

  render(false);
  expect(q("radio-discover")!.textContent!.toLowerCase()).not.toContain("bitpontos");

  click(q("radio-genre-vesztesegmentes"));
  expect(q("radio-genre-vesztesegmentes")!.textContent).toBe("Veszteségmentes");
  expect(names()).toEqual(FLAC_STATIONS.map((s) => s.name));
  // A kereső ezen a lapon nem ad több adót, ezért itt nem ajánljuk a bekapcsolását
  expect(q("radio-need-catalog")).toBeNull();
  expect(searches()).toEqual([]);

  // A FLAC-adók a saját műfajuknál is megmaradnak (pl. klasszikus)
  click(q("radio-genre-klasszikus"));
  expect(q("radio-need-catalog")).not.toBeNull();
  const klasszikusFlac = FLAC_STATIONS.filter((s) => s.genre === "klasszikus").map((s) => s.name);
  expect(klasszikusFlac.length).toBeGreaterThanOrEqual(5);
  for (const nev of klasszikusFlac) expect(names()).toContain(nev);
});

it("bekapcsolt állomáskeresőnél is az ellenőrzött FLAC-lista látszik, és név, ország, minőség szerint szűrhető", () => {
  render(true);
  click(q("radio-genre-vesztesegmentes"));
  wait(1000);
  expect(names()).toEqual(FLAC_STATIONS.map((s) => s.name));
  expect(searches()).toEqual([]);

  // Országszűrő: Svédország (Sveriges Radio P2)
  choose("radio-country", "SE");
  wait(1000);
  expect(names()).toEqual(["Sveriges Radio P2"]);
  expect(searches()).toEqual([]);

  // Névszűrő: Törökország nélkül, „RadioTEDU”
  choose("radio-country", "");
  type("RadioTEDU");
  wait(1000);
  expect(names()).toEqual(["RadioTEDU Jazz", "RadioTEDU Classic"]);
  expect(searches()).toEqual([]);

  // Minőségszűrő
  type("");
  choose("radio-quality", "320");
  wait(1000);
  expect(names()).toEqual(FLAC_STATIONS.filter((s) => s.bitrate >= 320).map((s) => s.name));
  expect(searches()).toEqual([]);
});

it("a Veszteségmentes gomb helye: a saját ország után, ha látszik; különben rögtön az Ajánlott után", () => {
  // Magyar (látszik a hazai) → ajanlott, hazai, vesztesegmentes, ...
  hely.zone = "Europe/Budapest";
  hely.lang = "hu-HU";
  render(false);
  expect(genreIds().slice(0, 4)).toEqual(["ajanlott", "hazai", "vesztesegmentes", "jazz"]);

  // Orosz kikapcsolt keresővel (nincs ajánlott orosz adó) → ajanlott, vesztesegmentes, ...
  act(() => root.unmount());
  root = createRoot(container);
  hely.zone = "Etc/Unknown";
  hely.lang = "ru-RU";
  render(false);
  expect(genreIds().slice(0, 3)).toEqual(["ajanlott", "vesztesegmentes", "jazz"]);
});

it.each([
  { nev: "svéd", zone: "Europe/Stockholm", lang: "sv-SE", code: "SE", offHasHome: true },
  { nev: "orosz", zone: "Etc/Unknown", lang: "ru-RU", code: "RU", offHasHome: false },
  { nev: "magyar", zone: "Europe/Budapest", lang: "hu-HU", code: "HU", offHasHome: true },
] as const)(
  "$nev beállítás ki- és bekapcsolt keresővel; kikapcsolt keresőnél egyetlen gomb sem vezet üres lapra",
  (e) => {
    // 1. Kikapcsolt kereső
    hely.zone = e.zone;
    hely.lang = e.lang;
    useRadioBrowse.setState(BROWSE, true);
    render(false);

    if (e.offHasHome) {
      expect(q("radio-genre-hazai")).not.toBeNull();
      expect(genreIds().slice(0, 3)).toEqual(["ajanlott", "hazai", "vesztesegmentes"]);
    } else {
      expect(q("radio-genre-hazai")).toBeNull();
      expect(genreIds().slice(0, 2)).toEqual(["ajanlott", "vesztesegmentes"]);
    }

    // Minden látható kategória- és műfajgomb ad legalább egy állomást kikapcsolt keresőnél
    for (const id of genreIds()) {
      click(q(`radio-genre-${id}`));
      expect(cards().length, `${e.nev} / ${id} nem lehet üres`).toBeGreaterThan(0);
    }

    // 2. Bekapcsolt kereső: minden esetben látszik a saját ország gombja, és katalógusból tölt
    act(() => root.unmount());
    root = createRoot(container);
    useRadioBrowse.setState(BROWSE, true);
    render(true);
    expect(q("radio-genre-hazai")).not.toBeNull();
    expect(genreIds().slice(0, 3)).toEqual(["ajanlott", "hazai", "vesztesegmentes"]);
    click(q("radio-genre-hazai"));
    wait(0);
    expect(searches().at(-1)).toMatchObject({ country: e.code, offset: 0 });
  },
  15000
);

it("a hazai kiválasztása után kikapcsolt kereső az Ajánlottat mutatja, nem üres lapot", () => {
  hely.zone = "Etc/Unknown";
  hely.lang = "ru-RU";
  render(true);

  click(q("radio-genre-hazai"));
  wait(0);
  expect(searches().at(-1)).toMatchObject({ country: "RU" });
  expect(q("radio-genre-hazai")!.getAttribute("aria-pressed")).toBe("true");

  // Kikapcsoljuk az állomáskeresőt
  act(() => usePlayerStore.setState({ radioCatalog: false } as never));
  expect(q("radio-genre-hazai")).toBeNull();
  expect(q("radio-genre-ajanlott")!.getAttribute("aria-pressed")).toBe("true");
  expect([...document.querySelectorAll("h3")].map((h) => h.textContent)[0]).toBe("Veszteségmentes");
  expect(cards().length).toBeGreaterThan(0);
});
