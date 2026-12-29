// @vitest-environment jsdom
// Dalszöveg a Most szól nézetben (elfogadott rajz, 2026-12-26): a szóló sor kiválasztása, a motor üzenetei, a kapcsoló,
// számváltás, tekerés, kézi görgetés, billentyűzet, csökkentett mozgás és a teljes képernyő. Minden szöveg kitalált.
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { useAppStore } from "@/store/appStore";
import { lineAt, LYRICS_RETRY_MS, STORAGE_NP_LYRICS, setLyricsOn, useLyricsStore } from "@/store/lyricsStore";
import { usePlayerStore } from "@/store/playerStore";
import { CoverCard } from "@/views/nowplaying/CoverCard";
import { LYRICS_GRACE_MS } from "@/views/nowplaying/Lyrics";
import type { ServerMessage } from "@/ws/protocol";
import * as session from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const q = <E extends HTMLElement = HTMLElement>(id: string) => document.querySelector<E>(`[data-testid="${id}"]`);
const LINES = [
  { t: 1, text: "Üres a peron" },
  { t: 3, text: "alszik a váltó" },
  { t: 5, text: "" },
  { t: 7, text: "Hajnali vonat\nMorning train" },
];

let sent: Array<Record<string, unknown>>;
let host: HTMLDivElement;
let root: Root;
let reduced = false;
const animate = vi.fn();

const ingest = (m: Record<string, unknown>) => act(() => usePlayerStore.getState().ingestServerMessage(m as unknown as ServerMessage));
const status = (media: Record<string, unknown> = {}) =>
  ingest({
    type: "status",
    media: {
      available: true, app: "Aqulify", title: "Hajnali vonat", artist: "Kitalált Trió", album: "Próba", playing: true, position: 0,
      duration: 60, art: "", can: { play: false, pause: true, next: true, previous: true, seek: true }, ...media,
    },
  });
const lyrics = (id: string, extra: Record<string, unknown> = {}) =>
  ingest({ type: "media_lyrics", id, source: "lrc", synced: true, lines: LINES, ...extra });
const active = () => [...document.querySelectorAll('[aria-current="true"]')].map((e) => e.textContent);
const click = (id: string) => act(() => q(id)!.click());
const key = (k: string) => act(() => document.activeElement!.dispatchEvent(new KeyboardEvent("keydown", { key: k, bubbles: true, cancelable: true })));

beforeAll(() => {
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8"), sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
});

beforeEach(() => {
  vi.useFakeTimers({ now: 1_000_000 });
  localStorage.clear();
  setLyricsOn(false);
  reduced = false;
  animate.mockReset();
  window.matchMedia = ((m: string) => ({ matches: reduced && m.includes("reduced-motion"), addEventListener() {}, removeEventListener() {} })) as never;
  (HTMLElement.prototype as unknown as { animate: unknown }).animate = animate;
  // jsdom nem számol elrendezést: minden sor 50 px, az ablak 400 px magas
  vi.spyOn(HTMLElement.prototype, "offsetHeight", "get").mockReturnValue(50);
  vi.spyOn(HTMLElement.prototype, "clientHeight", "get").mockReturnValue(400);
  vi.spyOn(HTMLElement.prototype, "offsetTop", "get").mockImplementation(function (this: HTMLElement) {
    return this.tagName === "LI" ? 160 + 50 * [...this.parentElement!.children].indexOf(this) : 0;
  });
  sent = [];
  vi.spyOn(session, "sendEngineMessage").mockImplementation((m) => {
    sent.push(m as unknown as Record<string, unknown>);
    return true;
  });
  useAppStore.setState({ lang: "hu", activeView: "cover", connectionPhase: "connected", occluded: false, gfxMode: "full" });
  useLyricsStore.setState({ id: "", doc: null, requestedAt: 0 });
  usePlayerStore.setState({ mediaSwitchPos: null, skipHoldUntil: 0, playHoldUntil: 0, seekHold: null, mediaArtUrl: null });
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
  act(() => root.render(<CoverCard />));
});

afterEach(() => {
  act(() => root.unmount());
  host.remove();
  vi.restoreAllMocks();
  vi.useRealTimers();
});

describe("a szóló sor", () => {
  it("a helyhez tartozó sort adja, az első sor előtt egyiket sem", () => {
    expect([0, 0.99, 1, 2.9, 3, 5, 6.9, 7, 500].map((p) => lineAt(LINES, p))).toEqual([-1, -1, 0, 0, 1, 2, 2, 3, 3]);
    expect(lineAt([], 5)).toBe(-1);
  });

  it("az állapotüzenetek kis ingadozására nem ugrik vissza, valódi visszatekerésre igen", () => {
    expect(lineAt(LINES, 2.9, 1)).toBe(1);
    expect(lineAt(LINES, 2.7, 1)).toBe(0);
    expect(lineAt(LINES, 1.2, 3)).toBe(0);
  });
});

describe("a motor üzenetei", () => {
  it("új azonosítónál egyszer kér, az elveszett választ később újra kéri, idegen választ nem fogad el", () => {
    const asked = () => sent.filter((m) => m.type === "get_media_lyrics").map((m) => m.id);
    status({ lyrics: "a1" });
    status({ lyrics: "a1", position: 0.5 });
    expect(asked()).toEqual(["a1"]);
    act(() => vi.advanceTimersByTime(LYRICS_RETRY_MS + 1));
    status({ lyrics: "a1" });
    expect(asked()).toEqual(["a1", "a1"]);
    lyrics("regi");
    expect(useLyricsStore.getState().doc).toBeNull();
    lyrics("a1");
    act(() => vi.advanceTimersByTime(LYRICS_RETRY_MS + 1));
    status({ lyrics: "a1" });
    expect(asked()).toHaveLength(2);
  });

  it("a hibás sorokat kihagyja, a sorok nélküli válasz szöveg nélküli számot jelent", () => {
    status({ lyrics: "a1" });
    lyrics("a1", { lines: [{ t: 1, text: "jó" }, { t: "x", text: "rossz" }, null, { t: 2 }] });
    expect(useLyricsStore.getState().doc!.lines).toEqual([{ t: 1, text: "jó" }]);
    status({ lyrics: "a2" });
    ingest({ type: "media_lyrics", id: "a2" });
    expect(q("btn-np-lyrics")).not.toBeNull(); // az előző szám szövege után még vár
    act(() => vi.advanceTimersByTime(LYRICS_GRACE_MS + 1));
    expect(q("btn-np-lyrics")).toBeNull();
  });
});

describe("Most szól", () => {
  it("szöveg nélkül nincs gomb, és a nézet a megszokott", () => {
    status();
    expect(q("btn-np-lyrics")).toBeNull();
    expect(q("cover-card")!.className).toBe("aq-np-cover-card");
    expect(q("np-title")!.textContent).toBe("Hajnali vonat");
  });

  it("a kapcsoló alapból ki; bekapcsolva a szöveg és a forrása látszik, a választás megmarad", () => {
    status({ lyrics: "a1" });
    lyrics("a1");
    expect(q("btn-np-lyrics")!.getAttribute("aria-pressed")).toBe("false");
    expect(q("np-lyrics")).toBeNull();
    click("btn-np-lyrics");
    expect(q("btn-np-lyrics")!.getAttribute("aria-pressed")).toBe("true");
    expect(localStorage.getItem(STORAGE_NP_LYRICS)).toBe("1");
    expect(q("cover-card")!.className).toContain("aq-np-cover-card--lyrics");
    expect(q("lyrics-source")!.textContent).toBe("LRC-fájlból · időzített");
    // a paritás: a cím, az előadó, az album és a jelvények megmaradnak
    for (const id of ["cover-artwork", "np-title", "np-artist", "np-album", "cover-app-badge"]) expect(q(id), id).not.toBeNull();
    click("btn-np-lyrics");
    expect(q("np-lyrics")).toBeNull();
    expect(localStorage.getItem(STORAGE_NP_LYRICS)).toBe("0");
  });

  it("a szóló sor a zenével halad, szünetben áll, tekerés után azonnal a jó sor szól", () => {
    act(() => setLyricsOn(true));
    status({ lyrics: "a1" });
    lyrics("a1");
    expect(active()).toEqual([]);
    act(() => vi.advanceTimersByTime(1010));
    expect(active()).toEqual(["Üres a peron"]);
    act(() => vi.advanceTimersByTime(2000));
    expect(active()).toEqual(["alszik a váltó"]);
    act(() => usePlayerStore.getState().seekTo(7.5));
    expect(active()).toEqual(["Hajnali vonatMorning train"]);
    act(() => usePlayerStore.getState().seekTo(1.5));
    expect(active()).toEqual(["Üres a peron"]);
    status({ lyrics: "a1", position: 2, playing: false });
    act(() => vi.advanceTimersByTime(20000));
    expect(active()).toEqual(["Üres a peron"]);
  });

  it("a szóló sor az ablak 40%-ánál áll, és csak a transform mozog; nagy ugrásnál és csökkentett mozgásnál nincs mozgás", () => {
    act(() => setLyricsOn(true));
    status({ lyrics: "a1", position: 1.1 });
    lyrics("a1");
    const win = q("lyrics-window")!;
    expect(win.scrollTop).toBe(160 + 25 - 160);
    expect(animate).not.toHaveBeenCalled(); // megnyitáskor a helyén jelenik meg
    status({ lyrics: "a1", position: 3.1 });
    expect(win.scrollTop).toBe(75);
    expect(animate).toHaveBeenCalledTimes(1);
    expect(animate.mock.calls[0]![0]).toEqual([{ transform: "translateY(50px)" }, { transform: "none" }]);
    act(() => useAppStore.setState({ gfxMode: "low" }));
    status({ lyrics: "a1", position: 7.1 });
    expect(win.scrollTop).toBe(175);
    expect(animate).toHaveBeenCalledTimes(1);

    act(() => root.unmount());
    animate.mockReset();
    reduced = true;
    useAppStore.setState({ gfxMode: "full" });
    root = createRoot(host);
    act(() => root.render(<CoverCard />));
    status({ lyrics: "a1", position: 1.1 });
    status({ lyrics: "a1", position: 3.1 });
    expect(q("lyrics-window")!.scrollTop).toBe(75);
    expect(animate).not.toHaveBeenCalled();
  });

  it("sorra kattintva oda teker; ha a szám nem tekerhető, nem küld semmit", () => {
    act(() => setLyricsOn(true));
    status({ lyrics: "a1" });
    lyrics("a1");
    click("lyrics-line-3");
    expect(sent.filter((m) => m.action === "seek")).toEqual([{ type: "media", action: "seek", position: 7 }]);
    expect(active()).toEqual(["Hajnali vonatMorning train"]);
    status({ lyrics: "a1", can: { pause: true, seek: false } });
    expect(q("lyrics-line-1")!.getAttribute("aria-disabled")).toBe("true");
    click("lyrics-line-1");
    expect(sent.filter((m) => m.action === "seek")).toHaveLength(1);
  });

  it("kézi görgetés után a követés megáll, a gomb visszaviszi", () => {
    act(() => setLyricsOn(true));
    status({ lyrics: "a1", position: 1.1 });
    lyrics("a1");
    const win = q("lyrics-window")!;
    expect(q("btn-lyrics-follow")).toBeNull();
    act(() => win.dispatchEvent(new WheelEvent("wheel", { deltaY: 100, bubbles: true })));
    win.scrollTop = 999;
    status({ lyrics: "a1", position: 3.1 });
    expect(active()).toEqual(["alszik a váltó"]);
    expect(win.scrollTop).toBe(999);
    click("btn-lyrics-follow");
    expect(win.scrollTop).toBe(75);
    expect(q("btn-lyrics-follow")).toBeNull();
  });

  it("billentyűzet: egyetlen Tab-megálló, a nyilak lépkednek, az Enter teker; a hangszeres résznek neve van", () => {
    act(() => setLyricsOn(true));
    status({ lyrics: "a1", position: 1.1 });
    lyrics("a1");
    const stops = () => [...document.querySelectorAll<HTMLElement>(".aq-ly-line")].filter((e) => e.tabIndex === 0);
    expect(stops().map((e) => e.dataset.testid)).toEqual(["lyrics-line-0"]);
    act(() => stops()[0]!.focus());
    key("ArrowDown");
    key("ArrowDown");
    expect(document.activeElement).toBe(q("lyrics-line-2"));
    expect(q("lyrics-line-2")!.getAttribute("aria-label")).toBe("hangszeres rész");
    expect(stops()).toHaveLength(1);
    expect(q("btn-lyrics-follow")).not.toBeNull();
    key("End");
    expect(document.activeElement).toBe(q("lyrics-line-3"));
    key("Home");
    expect(document.activeElement).toBe(q("lyrics-line-0"));
    expect(q("lyrics-line-3")!.tagName).toBe("BUTTON"); // az Enter és a Szóköz a böngésző szerint kattint
    // magától semmit nem olvas fel a zenére
    expect(document.querySelector("[aria-live], [role=status], [role=log]")).toBeNull();
  });

  it("jobbról balra író sor: az irányt a gomb a saját szövegéből veszi, a fordítás külön", () => {
    act(() => setLyricsOn(true));
    status({ lyrics: "h1" });
    lyrics("h1", { lines: [{ t: 0, text: "שורה בדויה\nInvented line" }, { t: 9, text: "x" }] });
    const line = q("lyrics-line-0")!;
    expect(line.getAttribute("dir")).toBe("auto");
    // Saját dir-ű gyermek szövegét a böngésző kihagyja a gomb irányának megállapításából
    expect([...line.children].map((e) => e.getAttribute("dir"))).toEqual([null, "auto"]);
  });

  it("a Szóköz a soron is lejátszás / szünet, nem tekerés (egérkattintás után a sor fókuszban marad)", () => {
    act(() => setLyricsOn(true));
    status({ lyrics: "a1", position: 5.5 });
    lyrics("a1");
    click("lyrics-line-1");
    act(() => q("lyrics-line-1")!.focus());
    sent.length = 0;
    const press = (type: string, repeat = false) => {
      const e = new KeyboardEvent(type, { key: " ", code: "Space", bubbles: true, cancelable: true, repeat });
      act(() => void document.activeElement!.dispatchEvent(e));
      return e.defaultPrevented; // enélkül a böngésző a gombra kattintana
    };
    expect([press("keydown"), press("keydown", true), press("keyup")]).toEqual([true, true, true]);
    expect(sent).toEqual([{ type: "media", action: "pause" }]);
  });

  it("állapotüzenetre egyetlen sor sem rajzolódik újra, sorváltáskor csak az érintettek", () => {
    act(() => setLyricsOn(true));
    status({ lyrics: "a1", position: 1.1 });
    lyrics("a1", { lines: Array.from({ length: 300 }, (_, i) => ({ t: 1 + i * 2, text: `sor ${i}` })) });
    const split = vi.spyOn(String.prototype, "split"); // soronként egyszer fut a rajzoláskor
    const drawn = () => split.mock.contexts.filter((c) => /^sor \d+$/.test(String(c))).length;
    status({ lyrics: "a1", position: 1.6 });
    status({ lyrics: "a1", position: 2.1 });
    expect(drawn()).toBe(0);
    status({ lyrics: "a1", position: 3.1 });
    expect(active()).toEqual(["sor 1"]);
    expect(drawn()).toBe(2);
  });
  it("időzítés nélküli szöveg: görgethető szöveg, kiemelés és követés nélkül", () => {
    act(() => setLyricsOn(true));
    status({ lyrics: "p1" });
    lyrics("p1", { source: "tag", synced: false, lines: [{ text: "Első" }, { text: "" }, { text: "Harmadik" }] });
    expect(q("lyrics-source")!.textContent).toBe("A hangfájl címkéjéből · időzítés nélkül");
    expect(q("lyrics-plain")!.tabIndex).toBe(0);
    expect(q("lyrics-plain")!.querySelectorAll("p")).toHaveLength(3);
    expect(active()).toEqual([]);
    expect(document.querySelector(".aq-ly-line")).toBeNull();
  });

  it("számváltáskor az osztott nézet kivárja az új szöveget, a régit nem mutatja; szöveg nélkül visszaáll a nagy borító", () => {
    act(() => setLyricsOn(true));
    status({ lyrics: "a1", position: 3.1 });
    lyrics("a1");
    status({ title: "Üveghegy" });
    expect(q("cover-card")!.className).toContain("--lyrics");
    expect(q("np-lyrics")!.textContent).not.toContain("peron");
    status({ title: "Üveghegy", lyrics: "b1" });
    lyrics("b1", { lines: [{ t: 0, text: "Új sor" }, { t: 9, text: "Másik" }] });
    expect(active()).toEqual(["Új sor"]);
    status({ title: "Sós szél" });
    act(() => vi.advanceTimersByTime(LYRICS_GRACE_MS + 1));
    expect(q("cover-card")!.className).toBe("aq-np-cover-card");
    expect(q("btn-np-lyrics")).toBeNull();
    status({ title: "Lassú folyó", lyrics: "c1" });
    lyrics("c1");
    expect(q("np-lyrics")).not.toBeNull(); // a választás megmaradt
  });
});

describe("fókusz számváltáskor", () => {
  it("a Dalszöveg és a Teljes képernyő gomb egy pillanatra sem kerül ki a lapról, a fókusz megmarad", () => {
    act(() => setLyricsOn(true));
    status({ lyrics: "a1" });
    lyrics("a1");
    for (const id of ["btn-np-lyrics", "btn-lyrics-fullscreen"]) {
      const btn = q(id)!;
      act(() => btn.focus());
      status({ title: "Üveghegy" });
      expect(q(id), id).toBe(btn);
      expect(document.activeElement, id).toBe(btn);
      status({ title: "Üveghegy", lyrics: "a1" });
      lyrics("a1");
      expect(document.activeElement, id).toBe(btn);
    }
  });
});
describe("teljes képernyő", () => {
  it("megnyílik, a szóló sort mutatja, Esc-re bezár, és a fókusz visszakerül a gombra", () => {
    act(() => setLyricsOn(true));
    status({ lyrics: "a1", position: 1.1 });
    lyrics("a1");
    click("btn-lyrics-fullscreen");
    const dlg = q("lyrics-fullscreen")!;
    expect(dlg.getAttribute("role")).toBe("dialog");
    expect(dlg.getAttribute("aria-label")).toBe("Dalszöveg teljes képernyőn");
    expect(dlg.querySelector('[aria-current="true"]')!.textContent).toBe("Üres a peron");
    act(() => window.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape", bubbles: true, cancelable: true })));
    expect(q("lyrics-fullscreen")).toBeNull();
    expect(document.activeElement).toBe(q("btn-lyrics-fullscreen"));
  });

  it("az állapotüzenetek nem indítják újra a keretet: az ablak egyszer kér teljes képernyőt, a fókusz a helyén marad", () => {
    const win = window as unknown as { aetherWindowFullscreen?: (on: boolean) => void };
    const calls: boolean[] = [];
    win.aetherWindowFullscreen = (on) => calls.push(on);
    act(() => setLyricsOn(true));
    status({ lyrics: "a1", position: 1.1 });
    lyrics("a1");
    click("btn-lyrics-fullscreen");
    act(() => q("lyrics-fs-play")!.focus());
    for (let i = 0; i < 4; i++) status({ lyrics: "a1", position: 1.5 + i });
    expect(calls).toEqual([true]);
    expect(document.activeElement).toBe(q("lyrics-fs-play"));
    click("btn-lyrics-fs-exit");
    expect(calls).toEqual([true, false]);
    delete win.aetherWindowFullscreen;
  });

  it("Tab-csapda: a lista egyetlen megállója számít, a többi sor nem", () => {
    act(() => setLyricsOn(true));
    status({ lyrics: "a1", position: 3.1 });
    lyrics("a1");
    click("btn-lyrics-fullscreen");
    const dlg = q("lyrics-fullscreen")!;
    const tab = (shiftKey: boolean) => {
      const e = new KeyboardEvent("keydown", { key: "Tab", shiftKey, bubbles: true, cancelable: true });
      act(() => void document.activeElement!.dispatchEvent(e));
      return e.defaultPrevented;
    };
    const current = dlg.querySelector<HTMLElement>('[data-testid="lyrics-line-1"]')!;
    const exit = q("btn-lyrics-fs-exit")!;
    act(() => current.focus());
    expect(tab(true)).toBe(true); // az első megálló a szóló sor, nem a 0. sor
    expect(document.activeElement).toBe(exit);
    expect(tab(false)).toBe(true);
    expect(document.activeElement).toBe(current);
  });
  it("szöveg nélküli számnál nyitva marad, és kiírja, hogy nincs szöveg", () => {
    act(() => setLyricsOn(true));
    status({ lyrics: "a1" });
    lyrics("a1");
    click("btn-lyrics-fullscreen");
    status({ title: "Üveghegy" });
    expect(q("lyrics-fullscreen")!.textContent).not.toContain("nincs dalszöveg");
    act(() => vi.advanceTimersByTime(LYRICS_GRACE_MS + 1));
    expect(q("lyrics-fullscreen")!.textContent).toContain("Ehhez a számhoz nincs dalszöveg.");
    expect(q("lyrics-fullscreen")!.querySelector("h2")!.textContent).toBe("Üveghegy");
    status({ title: "Lassú folyó", lyrics: "c1", position: 3.2 });
    lyrics("c1");
    expect(q("lyrics-fullscreen")!.querySelector('[aria-current="true"]')!.textContent).toBe("alszik a váltó");
  });
});