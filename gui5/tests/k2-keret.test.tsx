// @vitest-environment jsdom
// K2 – a közös keret maradéka az elfogadott A terv szerint (asztal-A-*-4.png, -5.png): a fejléc sorrendje és nevei,
// a „…” menü tartalma, a márka verziócímkéje, az egysoros lejátszósáv, a halvány háttérderengés és az album
// számlistájában a szóló szám kiemelése. A valódi komponenseket és a valódi tárakat használja.
import fs from "node:fs";
import path from "node:path";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { Disc3, Library, Settings, SlidersHorizontal, Wrench } from "lucide-react";
import { PlayerBar } from "@/components/PlayerBar";
import { TopRightControls } from "@/components/TopRightControls";
import { HelpDialog } from "@/help/HelpDialog";
import { InspektorShell } from "@/shell/inspektor/Shell";
import type { ShellNavItem } from "@/shell/types";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { useStreamerStore } from "@/store/streamerStore";
import { useSystemStore } from "@/store/systemStore";
import { useTopbarStore } from "@/store/topbarStore";
import { AlbumsPane } from "@/views/library/AlbumsPane";
import * as wsSession from "@/ws/session";
import { loadI18nAndRo } from "./measureHarness";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const INITIAL_APP = useAppStore.getState();
const INITIAL_SYS = useSystemStore.getState();
const INITIAL_PLAYER = usePlayerStore.getState();

const NAV: readonly ShellNavItem[] = [
  { id: "sound", label: "Hangzás", shortcut: "Alt+1", icon: <SlidersHorizontal size={14} /> },
  { id: "library", label: "Zenetár", shortcut: "Alt+2", icon: <Library size={14} /> },
  { id: "cover", label: "Most szól", shortcut: "Alt+3", icon: <Disc3 size={14} /> },
  { id: "tools", label: "Eszközök", shortcut: "Alt+4", icon: <Wrench size={14} /> },
  { id: "settings", label: "Beállítások", shortcut: "Alt+5", icon: <Settings size={14} /> },
];

const css = (rel: string) => fs.readFileSync(path.resolve(process.cwd(), rel), "utf8");
/** Egy szabály törzse a pontos szelektor alapján (az első előfordulás). */
function rule(sheet: string, selector: string): string {
  const esc = selector.replace(/[.*+?^${}()|[\]\\]/g, "\\$&").replace(/\s+/g, "\\s+");
  const m = sheet.match(new RegExp(`(?:^|[},])\\s*${esc}\\s*\\{([^}]*)\\}`, "m"));
  expect(m, selector).not.toBeNull();
  return m![1]!;
}

let container: HTMLDivElement;
let root: Root;
const q = (id: string) => document.querySelector<HTMLElement>(`[data-testid="${id}"]`);
const ids = (el: Element) => [...el.querySelectorAll<HTMLElement>("[data-testid]")].map((e) => e.dataset.testid);

beforeAll(() => loadI18nAndRo());

beforeEach(() => {
  localStorage.clear();
  vi.spyOn(wsSession, "sendEngineMessage").mockImplementation(() => true);
  useAppStore.setState(
    {
      ...INITIAL_APP,
      lang: "hu",
      connectionPhase: "connected",
      engineVersion: "5.4.0",
      sampleRate: 96000,
      outputRate: 96000,
      activeTargetId: "local",
      targets: [{ id: "nappali", name: "Nappali" } as never],
      activeView: "library",
    },
    true
  );
  useSystemStore.setState(
    { ...INITIAL_SYS, lastStatus: { sr: 96000, platform: "linux", source: "PipeWire", dspActive: true } as never },
    true
  );
  usePlayerStore.setState(INITIAL_PLAYER, true);
  useStreamerStore.getState().reset();
  useTopbarStore.setState({ tier: 0 });
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
  useTopbarStore.setState({ tier: 0 });
  vi.restoreAllMocks();
});

describe("K2 – fejléc az A terv szerint", () => {
  it("a jobb oldal sorrendje: gépválasztó, gép hozzáadása, „Élő · ráta”, Támogatás, nyelv, téma, Súgó, „…”", () => {
    act(() => root.render(<TopRightControls />));
    const inner = container.querySelector(".e2-topright-inner")!;
    expect(ids(inner)).toEqual([
      "select-target-machine",
      "btn-add-target",
      "engine-status",
      "engine-status-text",
      "btn-top-support",
      "top-lang-select",
      "btn-theme-toggle",
      "btn-open-help",
      "btn-top-more",
    ]);
    // a „…” menü Támogatás pontja csak a menüben van; a díszítő ikonok (rádió, wifi) kimaradtak
    expect(q("btn-open-support")).toBeNull();
    expect(inner.querySelectorAll(":scope > svg")).toHaveLength(0);

    // a jelvény látható szövege az állapot és a ráta; a verzió a névben és a buboréksúgóban van
    const badge = q("engine-status")!;
    expect(badge.textContent).toBe("Élő· 96 kHz");
    expect(q("engine-status-text")!.textContent).toBe("Élő");
    expect(badge.getAttribute("aria-label")).toBe("Élő · Motor v5.4.0 · 96 kHz");
    expect(badge.getAttribute("title")).toContain("Motor v5.4.0 · 96 kHz");
    expect(badge.getAttribute("role")).toBe("status");

    // a választók neve megvan (a nyelvé és a gépé is)
    expect(q("select-target-machine")!.getAttribute("aria-label")!.length).toBeGreaterThan(2);
    expect(q("top-lang-select")!.getAttribute("aria-label")).toBe("Nyelv");
    expect((q("top-lang-select") as HTMLSelectElement).value).toBe("hu");
  });

  it("a csak ikonos gombok buboréksúgót és hozzáférhető nevet kapnak, az ikon a képernyőolvasó elől rejtve van", () => {
    act(() => root.render(<TopRightControls />));
    const expected: Record<string, string> = {
      "btn-add-target": "Gép hozzáadása",
      "btn-open-help": "Súgó",
    };
    for (const id of ["btn-add-target", "btn-theme-toggle", "btn-open-help", "btn-top-more"]) {
      const b = q(id)!;
      expect(b.textContent, id).toBe("");
      expect(b.getAttribute("aria-label")!.length, id).toBeGreaterThan(2);
      expect(b.getAttribute("title"), id).toBe(b.getAttribute("aria-label"));
      expect(b.querySelector("svg")!.getAttribute("aria-hidden"), id).toBe("true");
      if (expected[id]) expect(b.getAttribute("aria-label"), id).toContain(expected[id]);
    }
  });

  it("motor nélkül a jelvény a valós állapotot írja (nem „Élő”), a Súgó és a téma él, a gép hozzáadása tiltott", async () => {
    act(() => useAppStore.setState({ connectionPhase: "disconnected" }));
    act(() => root.render(<><TopRightControls /><HelpDialog /></>));
    expect(q("engine-status-text")!.textContent).not.toBe("Élő");
    expect(q("engine-status-text")!.textContent!.length).toBeGreaterThan(3);
    expect(q("engine-status")!.querySelector(".e2-engine-rate")).toBeNull();
    expect((q("btn-add-target") as HTMLButtonElement).disabled).toBe(true);
    expect((q("btn-theme-toggle") as HTMLButtonElement).disabled).toBe(false);
    expect((q("btn-open-help") as HTMLButtonElement).disabled).toBe(false);
    await act(async () => q("btn-open-help")!.click());
    expect(useSystemStore.getState().activeModal).toBe("help");
    expect(q("dialog-help")).not.toBeNull();
  });

  it("ami a terven nincs, a „…” menüben van: Távirányító, Hibajelentés, Támogatás; keskenyen a nyelv és a gép is", async () => {
    act(() => root.render(<TopRightControls />));
    await act(async () => q("btn-top-more")!.click());
    const menu = q("top-more-menu")!;
    expect(ids(menu)).toEqual(["btn-open-remote", "btn-open-error-report", "btn-open-support"]);
    for (const id of ["btn-open-remote", "btn-open-error-report", "btn-open-support"]) {
      expect(q(id)!.textContent!.trim().length, id).toBeGreaterThan(3);
    }
    await act(async () => q("btn-open-remote")!.click());
    expect(useSystemStore.getState().activeModal).toBe("remote");

    // legkeskenyebb fokozat: a nyelv, a gépválasztó és a motor adatai is a menüben vannak
    act(() => useSystemStore.setState({ activeModal: null }));
    act(() => useTopbarStore.setState({ tier: 4 }));
    await act(async () => q("btn-top-more")!.click());
    expect(ids(q("top-more-menu")!)).toEqual([
      "btn-open-remote",
      "btn-open-error-report",
      "btn-open-support",
      "menu-language-trigger",
      "menu-target-trigger",
      "top-more-version",
    ]);
    expect(q("top-more-version")!.textContent).toContain("Motor v5.4.0 · 96 kHz");
  });

  it("a márka: „Aqulify” és a motor verziócímkéje; a fülek feliratosak, nevükben a gyorsbillentyűvel", () => {
    const shell = (
      <InspektorShell
        navItems={NAV}
        activeView="library"
        onSelectView={() => {}}
        slots={{ stage: <div /> }}
        topRight={<TopRightControls />}
        playerBar={<PlayerBar />}
        inspectorOpen={false}
        onToggleInspector={() => {}}
        onCloseInspector={() => {}}
        inspectorToggleLabel="Inspektor"
        mainNavAriaLabel="Fő navigáció"
        closeLabel="Bezárás"
      />
    );
    act(() => root.render(shell));
    const brand = container.querySelector(".e2-brand")!;
    expect(brand.querySelector(".e2-brand-name")!.textContent).toBe("Aqulify");
    expect(q("engine-version-text")!.textContent).toBe("5.4.0");
    expect(q("engine-version-text")!.getAttribute("title")).toBe("Motor v5.4.0");
    // nincs logódoboz: a rövid jel csak szöveg, és a képernyőolvasó elől rejtve van
    expect(brand.querySelector("img, svg")).toBeNull();
    expect(brand.querySelector(".e2-brand-mark")!.getAttribute("aria-hidden")).toBe("true");

    for (const n of NAV) {
      const tab = q(`tab-${n.id}`)!;
      expect(tab.querySelector(".aq-tab-label")!.textContent, n.id).toBe(n.label);
      expect(tab.getAttribute("title"), n.id).toContain(n.shortcut!);
      expect(tab.getAttribute("aria-label"), n.id).toContain(n.label);
    }
    // a fejléc és a lejátszósáv ugyanabban a keretben van, minden nézetben
    expect(container.querySelector("header.e2-topbar")).not.toBeNull();
    expect(container.querySelector("footer.e2-playerbar")).not.toBeNull();

    // motor nélkül nincs verziócímke (nem írunk ki nem ismert verziót)
    act(() => useAppStore.setState({ connectionPhase: "disconnected" }));
    expect(q("engine-version-text")).toBeNull();
  });

  it("CSS-szerződés: sima fejlécsáv hajszálvonallal, a fülekben nincs ikon, a derengés a terv szerint halvány", () => {
    const shell = css("src/shell/inspektor/shell.css");
    const top = rule(shell, ".e2-topbar");
    expect(top).toMatch(/background-color:\s*var\(--card-bg\)/);
    expect(top).toMatch(/border-bottom:\s*var\(--stroke\) solid var\(--card-edge\)/);
    expect(top).not.toMatch(/backdrop-filter|blur\(/);
    expect(rule(shell, ".e2-nav .aq-tab-icon")).toMatch(/display:\s*none/);
    expect(rule(shell, ".e2-brand-mark")).toMatch(/display:\s*none/);
    // a derengés erőssége a téma saját értéke szorozva a közös tényezővel: így minden témacsaládban halvány
    const atmo = rule(shell, ".e2-atmo");
    expect(atmo).toMatch(/opacity:\s*calc\(var\(--ambient-op\) \* var\(--ambient-k, 0\.32\)\)/);
    const k = Number(atmo.match(/--ambient-k, ([0-9.]+)/)![1]);
    expect(k).toBeGreaterThan(0.2);
    expect(k).toBeLessThan(0.45);
    // egyetlen téma sem írja felül a tényezőt, és a derengés sehol nem erősebb a saját alapjánál
    expect(css("src/styles/tokens.css")).not.toMatch(/--ambient-k\s*:/);
    // a választók magassága a kapszula tokenjével áll be (nem közvetlen height)
    expect(rule(shell, ".e2-top-select")).toMatch(/--aq-select-h:\s*32px/);
    expect(rule(shell, ".e2-top-select")).not.toMatch(/(^|[;\s])height\s*:/);
  });
});

describe("K2 – lejátszósáv egy sorban", () => {
  function playing(over: object = {}): void {
    usePlayerStore.setState({
      media: {
        available: true,
        playing: true,
        live: false,
        title: "Hajnali köd",
        artist: "Kitalált Zenekar",
        album: "Próbalemez",
        app: "Aqulify",
        artId: "",
        position: 72,
        positionAtMs: Date.now(),
        duration: 245,
        fmt: { rate: 96000, bits: 24, dsd: 0, codec: "FLAC" },
        can: { play: true, pause: true, next: true, previous: true, seek: true },
        ...over,
      } as never,
      volumeAvailable: true,
      volumeLevel: 0.64,
      volumeMuted: false,
      queueCount: 3,
      queueIndex: 0,
    });
  }

  it("négy rész egymás után: a szám, a szállítógombok, a hosszú csúszka két idővel, a kimenet és a hangerő", () => {
    playing();
    act(() => root.render(<PlayerBar />));
    expect([...container.children].map((c) => c.className.split(" ")[0])).toEqual([
      "aq-pb-track",
      "aq-pb-transport",
      "aq-pb-seek",
      "aq-pb-out",
    ]);
    // 1. borító, cím, alatta az előadó és a formátumcímke
    const track = container.querySelector(".aq-pb-track")!;
    expect(ids(track).filter((i) => i!.startsWith("player-"))).toEqual([
      "player-art-btn",
      "player-title",
      "player-subtitle",
      "player-fmt-badge",
    ]);
    expect(q("player-title")!.textContent).toBe("Hajnali köd");
    expect(q("player-subtitle")!.textContent).toBe("Kitalált Zenekar");
    expect(q("player-fmt-badge")!.parentElement).toBe(q("player-subtitle")!.parentElement);
    expect(q("player-fmt-badge")!.textContent!.length).toBeGreaterThan(2);

    // 2. szállítógombok a terv sorrendjében; mind ikonos, névvel és buboréksúgóval
    const transport = container.querySelector(".aq-pb-transport")!;
    expect([...transport.children].map((b) => (b as HTMLElement).dataset.testid)).toEqual([
      "player-shuffle",
      "player-prev",
      "player-play",
      "player-next",
      "player-stop",
      "player-repeat",
      "player-queue-btn",
      "player-open",
    ]);
    for (const b of transport.querySelectorAll("button")) {
      expect(b.getAttribute("aria-label")!.length, b.dataset.testid).toBeGreaterThan(2);
      // A Keverés buboréka az állapotát is kiírja („Keverés: ki”); a nevében az aria-pressed mondja
      const label = b.getAttribute("aria-label")!;
      expect(b.getAttribute("title"), b.dataset.testid).toBe(b.dataset.testid === "player-shuffle" ? `${label}: ki` : label);
    }
    expect(q("player-play")!.classList.contains("aq-btn-primary")).toBe(true);

    // 3. eltelt idő, csúszka, teljes idő
    const seek = container.querySelector(".aq-pb-seek")!;
    expect([...seek.children].map((c) => (c as HTMLElement).dataset.testid)).toEqual(["player-pos", "player-seek", "player-dur"]);
    expect(q("player-pos")!.textContent).toBe("1:12");
    expect(q("player-dur")!.textContent).toBe("4:05");
    expect(q("player-seek")!.getAttribute("aria-label")!.length).toBeGreaterThan(2);

    // 4. kimenet és hangerő
    const out = container.querySelector(".aq-pb-out")!;
    expect(out.querySelector('[data-testid="player-volume-box"]')).not.toBeNull();
    expect(ids(q("player-volume-box")!)).toEqual(["player-mute", "player-volume-slider", "player-volume-pct"]);
    expect(q("player-volume-pct")!.textContent).toBe("64%");
  });

  it("élő rádiónál nincs csúszka; a Most szól nézetben a szám adatai a színpadon vannak, a sávból kimaradnak", () => {
    playing({ live: true, duration: 0 });
    act(() => root.render(<PlayerBar />));
    expect(container.querySelector(".aq-pb-seek")).toBeNull();
    expect(q("player-title")).not.toBeNull();

    playing();
    act(() => useAppStore.setState({ activeView: "cover" }));
    expect(container.querySelector(".aq-pb-track")).toBeNull();
    expect([...container.children].map((c) => c.className.split(" ")[0])).toEqual(["aq-pb-transport", "aq-pb-seek", "aq-pb-out"]);
  });

  it("CSS-szerződés: egy sor, a csúszka kapja a szabad helyet, a lejátszás gomb lekerekített négyzet, keskenyen tör", () => {
    const shell = css("src/shell/inspektor/shell.css");
    const bar = rule(shell, ".e2-playerbar");
    expect(bar).toMatch(/display:\s*flex/);
    expect(bar).toMatch(/background-color:\s*var\(--card-bg\)/);
    expect(bar).not.toMatch(/flex-wrap:\s*wrap/);
    expect(rule(shell, ".aq-pb-seek")).toMatch(/flex:\s*1 1 0%/);
    expect(rule(shell, ".aq-pb-track")).toMatch(/flex:\s*0 1 \d+px/);
    const play = rule(shell, ':root:not([data-btn="metal"]) .e2-playerbar .aq-player-play');
    expect(play).toMatch(/width:\s*40px/);
    expect(play).toMatch(/height:\s*40px/);
    expect(play).toMatch(/border-radius:\s*var\(--r-ctl\)/);
    // keskeny ablak: két sor, még keskenyebben oszlop; a sáv magassága a tokenen át nő (a színpad nem csúszik alá)
    expect(shell).toMatch(/@media\s*\(max-width:\s*980px\)\s*\{[\s\S]*?--playerbar-h:\s*104px/);
    expect(shell).toMatch(/@media\s*\(max-width:\s*640px\)\s*\{[\s\S]*?--playerbar-h:\s*172px/);
  });
});

describe("K2 – Zenetár: a szóló szám kiemelése az album számlistájában", () => {
  const ALBUM = {
    id: "alb1",
    title: "Próbalemez",
    artist: "Kitalált Zenekar",
    year: 2024,
    art: false,
    duration: 600,
    tracks: [
      { id: "t1", track: 1, title: "Első", duration: 200 },
      { id: "t2", track: 2, title: "Második", duration: 200 },
      { id: "t3", track: 3, title: "Harmadik", duration: 200 },
    ],
  };

  function open(player: object): void {
    usePlayerStore.setState({
      libraryInfo: { ...INITIAL_PLAYER.libraryInfo, rev: 1, tracks: 3, albums: 1 },
      albums: [{ id: "alb1", title: "Próbalemez", artist: "Kitalált Zenekar", art: false }],
      albumsRev: 1,
      currentAlbum: ALBUM,
      ...player,
    } as never);
    act(() => root.render(<AlbumsPane />));
  }
  const rows = () => [...container.querySelectorAll<HTMLElement>(".aq-zt-szam")];

  it("a sor aktuális elemének azonosítója egyezik a zenetári számmal: az a sor kiemelt, és csak az", () => {
    open({
      media: { ...INITIAL_PLAYER.media, available: true, playing: true, title: "Második" },
      queueItems: [
        { id: "t1", title: "Első" },
        { id: "t2", title: "Második" },
      ],
      queueIndex: 1,
      queueCount: 2,
    });
    expect(rows()).toHaveLength(3);
    expect(rows().map((r) => r.dataset.playing ?? "")).toEqual(["", "true", ""]);
    expect(rows().map((r) => r.querySelector(".aq-zt-szam-fo")!.getAttribute("aria-current"))).toEqual([null, "true", null]);

    // a sor továbblép: a kiemelés követi
    act(() => usePlayerStore.setState({ queueIndex: 0 }));
    expect(rows().map((r) => r.dataset.playing ?? "")).toEqual(["true", "", ""]);
  });

  it("ha más szól (más album száma, rádió, vagy semmi), nincs kiemelés", () => {
    open({
      media: { ...INITIAL_PLAYER.media, available: true, playing: true, title: "Máshonnan" },
      queueItems: [{ id: "x9", title: "Máshonnan" }],
      queueIndex: 0,
      queueCount: 1,
    });
    expect(rows().some((r) => r.dataset.playing === "true")).toBe(false);

    // megállított lejátszás (nincs szám betöltve): a sor megmarad, de semmi nem szól
    act(() =>
      usePlayerStore.setState({
        media: { ...INITIAL_PLAYER.media, available: false },
        queueItems: [{ id: "t2", title: "Második" }],
        queueIndex: 0,
      } as never)
    );
    expect(rows().some((r) => r.dataset.playing === "true")).toBe(false);
  });

  it("CSS-szerződés: a kiemelés nem csak szín (félkövér cím), és a rámutatás nem írja felül", () => {
    const zt = css("src/styles/views/zenetar.css");
    expect(zt).toMatch(/\.aq-zt-szam\[data-playing="true"\],\s*\.aq-zt-szam\[data-playing="true"\]:hover/);
    expect(rule(zt, '.aq-zt-szam[data-playing="true"] .aq-zt-szam-cim > span')).toMatch(/font-weight:\s*600/);
  });
});
