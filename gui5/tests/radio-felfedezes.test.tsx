// Rádió → Felfedezés (5.5.1): ajánlottak, műfaj / ország / minőség szerinti böngészés laponként, belehallgatás és felvétel.
// A motornak küldött üzeneteket és a megjelenő tartalmat ellenőrzi, kitalált állomásokkal.
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, expect, it, vi } from "vitest";

const sent: Array<Record<string, unknown>> = [];
vi.mock("@/ws/session", async (orig) => ({
  ...(await orig<typeof import("@/ws/session")>()),
  sendEngineMessage: (m: Record<string, unknown>) => {
    sent.push(m);
    return true;
  },
}));
vi.mock("@/data/radioStations.json", () => ({
  default: [
    { name: "Kék Lámpás", url: "https://keklampas.example/s", genre: "jazz", country: "FR", codec: "AAC", bitrate: 192 },
    { name: "Délibáb Jazz", url: "https://delibab.example/s", genre: "jazz", country: "HU", codec: "MP3", bitrate: 320 },
    { name: "Kék Óra", url: "https://kekora.example/s", genre: "klasszikus", country: "AT", codec: "FLAC", bitrate: 900 },
  ],
}));

const hely = vi.hoisted(() => ({ orszag: "" }));
vi.mock("@/utils/homeCountry", async (orig) => ({ ...(await orig<typeof import("@/utils/homeCountry")>()), homeCountry: () => hely.orszag }));

import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { RADIO_BROWSE_TIMEOUT_MS, useRadioBrowse } from "@/store/radioBrowseStore";
import { countryOf } from "@/utils/homeCountry";
import { RadioPane } from "@/views/library/RadioPane";
import { loadI18nAndRo } from "./measureHarness";

const PLAYER = usePlayerStore.getState();
const BROWSE = useRadioBrowse.getState();
let container: HTMLDivElement;
let root: Root;
const q = (id: string) => document.querySelector(`[data-testid="${id}"]`) as HTMLElement | null;
const click = (el: Element | null | undefined) => {
  expect(el ?? null).not.toBeNull();
  act(() => (el as HTMLElement).click());
};
const cards = () => [...document.querySelectorAll<HTMLElement>('[data-testid="radio-card"]')];
const names = () => cards().map((c) => c.querySelector("b")!.textContent);
const searches = () => sent.filter((m) => m.type === "radio_search");
const wait = (ms: number) => act(() => void vi.advanceTimersByTime(ms));
const answer = (items: object[], more = false) =>
  act(() => usePlayerStore.getState().ingestServerMessage({ type: "radio_search", req: searches().at(-1)!.req, offset: 0, more, items } as never));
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
function render(player: object = {}, status: object = {}) {
  usePlayerStore.setState({ radioItems: [], radioCatalog: true, radioStatus: { browse: true, state: "idle", ...status }, ...player } as never);
  act(() => root.render(<RadioPane />));
  sent.length = 0;
}
const HIT = (n: number) => ({ name: `Adó ${n}`, url: `https://ado${n}.example/s`, codec: "MP3", bitrate: 128, country: "DE", tags: "jazz" });

beforeAll(() => loadI18nAndRo());
beforeEach(() => {
  vi.useFakeTimers();
  localStorage.clear();
  hely.orszag = "";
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

it("régebbi motornál (nincs browse) a korábbi elrendezés marad", () => {
  render({}, { browse: undefined });
  expect(q("radio-view-discover")).toBeNull();
  expect(q("radio-catalog-search")).not.toBeNull();
});

it("üres saját listánál a Felfedezés nyílik; saját állomásokkal a Saját állomásaim, darabszámmal", () => {
  render();
  expect(q("radio-discover")).not.toBeNull();
  act(() => root.unmount());
  root = createRoot(container);
  render({ radioItems: [{ id: "r1", name: "Tölgyfa Rádió", url: "https://tolgyfa.example/s" }] });
  expect(q("radio-discover")).toBeNull();
  expect(q("radio-row-r1")).not.toBeNull();
  expect(q("radio-view-own")!.textContent).toBe("Saját állomásaim1");
  click(q("radio-view-discover"));
  expect(q("radio-discover")).not.toBeNull();
});

it("az ajánlottak műfajonként csoportosítva látszanak, katalóguskérés nélkül; ország és minőség szerint szűrhetők", () => {
  render({ radioCatalog: false });
  wait(2000);
  expect(names()).toEqual(["Kék Óra", "Kék Lámpás", "Délibáb Jazz", "Kék Óra"]);
  expect([...document.querySelectorAll("h3")].map((h) => h.textContent)).toEqual(["Veszteségmentes", "Jazz", "Klasszikus"]);
  choose("radio-country", "HU");
  expect(names()).toEqual(["Délibáb Jazz"]);
  choose("radio-country", "");
  choose("radio-quality", "320");
  expect(names()).toEqual(["Kék Óra", "Délibáb Jazz", "Kék Óra"]);
  expect(searches()).toEqual([]);
});

it("kikapcsolt katalógusnál egy műfajnál a hozzá tartozó ajánlottak és a bekapcsoló áll, kérés nem megy ki", () => {
  render({ radioCatalog: false });
  click(q("radio-genre-jazz"));
  wait(2000);
  expect(names()).toEqual(["Kék Lámpás", "Délibáb Jazz"]);
  expect(searches()).toEqual([]);
  click(q("radio-need-catalog")!.querySelector("button"));
  expect(document.querySelector("[role=alertdialog]")!.textContent).toContain("radio-browser.info");
  expect(sent.filter((m) => m.type === "radio_catalog")).toEqual([]);
});

it("műfaj a katalógusból: a kérés a címkével, az országgal, a minőséggel és a lappal megy; a szűrő az első lapra visz", () => {
  render();
  click(q("radio-genre-jazz"));
  wait(0);
  expect(searches().at(-1)).toMatchObject({ tag: "jazz", offset: 0, limit: 24 });
  answer([HIT(1), HIT(2)], true);
  expect(names()).toEqual(["Adó 1", "Adó 2"]);
  expect(q("radio-page")!.textContent).toBe("1. oldal");
  expect((q("radio-page-prev") as HTMLButtonElement).disabled).toBe(true);
  click(q("radio-page-next"));
  wait(0);
  expect(searches().at(-1)).toMatchObject({ tag: "jazz", offset: 24 });
  answer([HIT(3)], false);
  expect(names()).toEqual(["Adó 3"]);
  expect(q("radio-page-next")!.getAttribute("aria-disabled")).toBe("true");
  choose("radio-country", "HU");
  wait(0);
  choose("radio-quality", "192");
  wait(0);
  expect(searches().at(-1)).toMatchObject({ tag: "jazz", country: "HU", bitrateMin: 192, offset: 0 });
});

it("gépelés közben két betűtől, szünet után keres; műfajon belül is; a kiürítés az ajánlottakhoz visz vissza", () => {
  render();
  type("k");
  wait(2000);
  expect(searches()).toEqual([]);
  type("ké");
  wait(200);
  type("kék");
  wait(500);
  expect(searches().map((m) => m.q)).toEqual(["kék"]);
  type("kék d");
  wait(2000);
  expect(searches()).toHaveLength(1);
  answer([HIT(7)]);
  wait(500);
  expect(searches().at(-1)).toMatchObject({ q: "kék d" });
  answer([HIT(8)]);
  expect(names()).toEqual(["Adó 8"]);
  type("");
  wait(500);
  expect(names()).toEqual(["Kék Óra", "Kék Lámpás", "Délibáb Jazz", "Kék Óra"]);
});

it("műfajnál állva a gépelés az összes állomás között keres, utána a műfaj szűkít; üres találatnál nincs rangsor-felirat", () => {
  render();
  click(q("radio-genre-jazz"));
  wait(0);
  answer([HIT(1)]);
  expect(document.querySelector("[role=status]")!.textContent).toBe("a legtöbbet hallgatott elöl");
  type("kék");
  wait(500);
  expect(q("radio-genre-ajanlott")!.getAttribute("aria-pressed")).toBe("true");
  expect(searches().at(-1)).toMatchObject({ q: "kék" });
  expect(searches().at(-1)!.tag).toBeUndefined();
  answer([]);
  expect(document.querySelector("[role=status]")!.textContent).toBe("");
  click(q("radio-genre-rock"));
  wait(500);
  expect(searches().at(-1)).toMatchObject({ q: "kék", tag: "rock" });
  answer([HIT(2)]);
  type("kék l"); // a kiválasztott szűkítés gépelés közben megmarad
  wait(500);
  expect(searches().at(-1)).toMatchObject({ q: "kék l", tag: "rock" });
});

it("a saját ország adói külön csoportban elöl állnak, és a katalógusból mind megkérhető; más ország is választható", () => {
  hely.orszag = "HU";
  render({ radioCatalog: false });
  expect([...document.querySelectorAll("h3")].map((h) => h.textContent)).toEqual(["Magyarország", "Veszteségmentes", "Jazz", "Klasszikus"]);
  expect(names()).toEqual(["Délibáb Jazz", "Kék Óra", "Kék Lámpás", "Kék Óra"]); // a hazai nem ismétlődik a műfajánál
  click(q("radio-genre-hazai"));
  expect(q("radio-genre-hazai")!.textContent).toBe("Magyarország");
  expect(names()).toEqual(["Délibáb Jazz"]);
  act(() => usePlayerStore.setState({ radioCatalog: true } as never));
  wait(0);
  expect(searches().at(-1)).toMatchObject({ country: "HU", offset: 0 });
  expect(searches().at(-1)!.tag).toBeUndefined();
  expect((q("radio-country") as HTMLSelectElement).value).toBe("HU");
  answer([HIT(1)]);
  choose("radio-country", "AT");
  wait(0);
  expect(searches().at(-1)).toMatchObject({ country: "AT" });
  answer([HIT(2)]);
  expect(document.querySelector("h3")!.textContent).toBe("Ausztria");
});

it("az ország a gép időzónájából adódik, annak híján a nyelvből; amit nem tudunk, azt nem találgatjuk", () => {
  expect(countryOf("Europe/Budapest", "en-US")).toBe("HU");
  expect(countryOf("Etc/UTC", "de-AT")).toBe("AT");
  expect(countryOf(undefined, "hu")).toBe("HU");
  expect(countryOf("Etc/UTC", "en")).toBe("");
  expect(countryOf(undefined, "???")).toBe("");
});

it("elmaradó válasznál és hibánál szöveg és Újra gomb; a régi kérés válasza nem írja felül az újat", () => {
  render();
  click(q("radio-genre-jazz"));
  wait(0);
  const old = searches().at(-1)!.req;
  click(q("radio-genre-rock"));
  wait(0);
  act(() => usePlayerStore.getState().ingestServerMessage({ type: "radio_search", req: old, items: [HIT(1)] } as never));
  expect(names()).toEqual([]);
  wait(RADIO_BROWSE_TIMEOUT_MS);
  expect(q("radio-discover")!.textContent).toContain("A szerver nem válaszolt időben.");
  click(q("radio-retry"));
  expect(searches().at(-1)).toMatchObject({ tag: "rock" });
  answer([HIT(2)]);
  expect(names()).toEqual(["Adó 2"]);
});

it("belehallgatás a listára vétel nélkül; a szóló kártya kiemelt és leállítható; a plusz a sajátok közé veszi", () => {
  render();
  const c = cards().find((x) => x.querySelector("b")!.textContent === "Kék Lámpás")!;
  const [play, add] = [...c.querySelectorAll("button")];
  click(play);
  expect(sent.at(-1)).toEqual({ type: "radio_try", name: "Kék Lámpás", url: "https://keklampas.example/s" });
  act(() => usePlayerStore.setState({ radioStatus: { browse: true, state: "playing", station: "try", url: "https://keklampas.example/s" } } as never));
  expect(cards().map((x) => x.dataset.on)).toEqual([undefined, "true", undefined, undefined]);
  expect(play!.getAttribute("aria-label")).toBe("Leállítás: Kék Lámpás");
  click(play);
  expect(sent.at(-1)).toEqual({ type: "radio_stop" });
  click(add);
  expect(sent.at(-1)).toEqual({ type: "radio_add", name: "Kék Lámpás", url: "https://keklampas.example/s" });
  act(() => usePlayerStore.setState({ radioItems: [{ id: "r9", name: "Kék Lámpás", url: "https://keklampas.example/s" }] } as never));
  expect((c.querySelectorAll("button")[1] as HTMLButtonElement).disabled).toBe(true);
  // A már felvett állomás a listából indul
  act(() => usePlayerStore.setState({ radioStatus: { browse: true, state: "idle" } } as never));
  click(c.querySelector("button"));
  expect(sent.at(-1)).toEqual({ type: "radio_play", id: "r9" });
});

it("ha az adó nem érhető el, a kártyáján ez olvasható", () => {
  render({}, { state: "error", station: "try", url: "https://delibab.example/s", error: "connect" });
  const c = cards().find((x) => x.querySelector("b")!.textContent === "Délibáb Jazz")!;
  expect(c.textContent).toContain("A szerver nem érhető el.");
  expect(c.dataset.on).toBeUndefined();
});
