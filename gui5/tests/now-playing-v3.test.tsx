// @vitest-environment jsdom
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { PlayerBar } from "@/components/PlayerBar";
import { SignalPathCard } from "@/components/SignalPathCard";
import { TopRightControls } from "@/components/TopRightControls";
import { InspektorShell } from "@/shell/inspektor/Shell";
import type { ShellNavItem } from "@/shell/types";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { useStreamerStore } from "@/store/streamerStore";
import { useSystemStore } from "@/store/systemStore";
import { useTopbarStore } from "@/store/topbarStore";
import { computeSignalBadge } from "@/utils/signalPathBadge";
import { buildNowPlayingViewSlots } from "@/views/NowPlayingView";
import { CORE_DSP_MODULES, EXTRA_DSP_MODULES, STORAGE_NP_DSP_OPEN } from "@/views/nowplaying/DspCard";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const NAV: readonly ShellNavItem[] = [
  { id: "sound", label: "Hangzás", shortcut: "Alt+1", icon: null },
  { id: "library", label: "Zenetár", shortcut: "Alt+2", icon: null },
  { id: "cover", label: "Most szól", shortcut: "Alt+3", icon: null },
  { id: "tools", label: "Eszközök", shortcut: "Alt+4", icon: null },
  { id: "settings", label: "Beállítások", shortcut: "Alt+5", icon: null },
];

beforeAll(() => {
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  if (typeof globalThis.ResizeObserver === "undefined") {
    (globalThis as unknown as { ResizeObserver: unknown }).ResizeObserver = class {
      observe() {}
      unobserve() {}
      disconnect() {}
    };
  }
});

describe("V3 2. lépés – Most szól, DSP-kártya, Lejátszósáv és Sor-inspektor", () => {
  let host: HTMLDivElement;
  let root: Root;

  beforeEach(() => {
    localStorage.clear();
    host = document.createElement("div");
    document.body.appendChild(host);
    root = createRoot(host);

    useAppStore.setState({
      lang: "hu",
      activeView: "cover",
      connectionPhase: "connected",
      engineVersion: "5.1.2",
      sampleRate: 96000,
      outputRate: 96000,
      masterBypass: false,
      activeTargetId: "local",
      targets: [],
    });
    useDspStore.setState((s) => ({
      modules: {
        ...s.modules,
        eq: false,
        convolver: false,
        mono: false,
        limiter: false,
        loudness: false,
        bass: false,
        crossfeed: false,
        autogain: false,
      },
      presetsDoc: { ...s.presetsDoc, active: "Semleges" },
      currentSink: "default",
      outputSinks: [],
    }));
    usePlayerStore.setState({
      media: {
        available: true,
        playing: true,
        live: false,
        title: "Teszt szám",
        artist: "Teszt előadó",
        album: "Teszt album",
        app: "Aqulify",
        artId: null,
        position: 30,
        positionAtMs: Date.now(),
        duration: 180,
        fmt: { rate: 96000, bits: 24, dsd: 0 },
        can: { play: true, pause: true, next: true, previous: true, seek: true },
      },
      mediaArtUrl: null,
      volumeAvailable: true,
      volumeLevel: 0.72,
      volumeMuted: false,
      queueItems: [
        { id: "t1", title: "Első szám", artist: "Előadó 1", duration: 180 } as never,
        { id: "t2", title: "Második szám", artist: "Előadó 2", duration: 215 } as never,
      ],
      queueCount: 2,
      queueIndex: 0,
      playlists: [{ id: "recent", name: "Recently added", count: 2 } as never],
    });
    useSystemStore.setState({
      lastStatus: {
        sr: 96000,
        platform: "linux",
        source: "PipeWire",
        dspActive: false,
        path: { transparent: true, rate: 96000 },
        volume: { level: 1, muted: false },
      } as never,
    });
    useStreamerStore.setState({
      target: null,
    });
    useTopbarStore.setState({ tier: 0 });
  });

  afterEach(async () => {
    await act(async () => root.unmount());
    host.remove();
    localStorage.clear();
    vi.restoreAllMocks();
  });

  function renderNowPlaying() {
    const slots = buildNowPlayingViewSlots();
    return act(async () => {
      root.render(
        <InspektorShell
          navItems={NAV}
          activeView="cover"
          onSelectView={() => {}}
          slots={slots}
          topRight={<TopRightControls />}
          playerBar={<PlayerBar />}
          inspectorOpen={true}
          onToggleInspector={() => {}}
          onCloseInspector={() => {}}
          inspectorToggleLabel="Inspektor"
          mainNavAriaLabel="Fő navigáció"
          closeLabel="Bezárás"
        />
      );
    });
  }

  it("3.2 data-testid paritás: megmaradt, új és megszűnt elemek (DSP-kártya csukva majd nyitva)", async () => {
    await renderNowPlaying();
    const q = (id: string) => host.querySelector(`[data-testid="${id}"]`);

    // Borító-kártya: megmaradt + új testid-k
    expect(q("now-playing-stage")).not.toBeNull();
    expect(q("cover-card")).not.toBeNull();
    expect(q("cover-artwork")).not.toBeNull();
    expect(q("cover-state-badge")).not.toBeNull();
    expect(q("cover-fmt-badge")?.textContent).toBe("24 bit / 96 kHz");
    expect(q("cover-app-badge")?.textContent).toBe("Aqulify");

    // Szándékosan áthelyezett / megszűnt elemek NEM jelennek meg a Most szólon
    expect(q("cover-preset-select")).toBeNull();
    expect(q("cover-ab-processed")).toBeNull();
    expect(q("cover-ab-original")).toBeNull();
    expect(q("cover-open-console")).toBeNull();

    // G1: a borító mellett nagy betűvel a cím (a lejátszósáv ebben a nézetben nem ismétli meg)
    expect(q("np-title")?.textContent).toBe(usePlayerStore.getState().media.title);

    // DSP-sáv alapból összecsukva: egysoros jelút felirattal, kapcsoló nem látszik (halk, elrejthető), részletek elrejtve
    expect(q("cover-quick-card")).not.toBeNull();
    expect(q("cover-quick-card")!.getAttribute("data-open")).toBe("false");
    expect(q("btn-np-dsp-toggle")!.getAttribute("aria-expanded")).toBe("false");
    expect(q("btn-np-dsp-toggle")!.textContent).toBe("Kinyitás");
    // P4 (2026-12-24): a sor az ablak alján van és felfelé nyílik, ezért zárva felfelé mutat a nyíl
    expect(q("btn-np-dsp-toggle")!.querySelector("svg")!.getAttribute("data-dir")).toBe("up");
    expect(q("signal-path-card")).toBeNull();
    expect(q("np-path-line")).not.toBeNull();
    expect(q("np-dsp-state-badge")).not.toBeNull();
    for (const m of [...CORE_DSP_MODULES, ...EXTRA_DSP_MODULES]) expect(q(`cover-quick-mod-${m.id}`), m.id).toBeNull();

    // Kinyitás: aria-expanded="true", aqulify_np_dsp_open="1", beágyazott signal-path-card + mind a 8 kapcsoló
    await act(async () => (q("btn-np-dsp-toggle") as HTMLButtonElement).click());
    expect(q("btn-np-dsp-toggle")!.getAttribute("aria-expanded")).toBe("true");
    // a gomb látható felirata a tényleges művelet (nyitva: Elrejtés), a „DSP” csak a képernyőolvasós névben van
    expect(q("btn-np-dsp-toggle")!.textContent).toBe("Elrejtés");
    expect(q("btn-np-dsp-toggle")!.getAttribute("aria-label")).toBe("DSP – Elrejtés");
    // P4: nyitva lefelé mutat (arra csukódik)
    expect(q("btn-np-dsp-toggle")!.querySelector("svg")!.getAttribute("data-dir")).toBe("down");
    expect(localStorage.getItem(STORAGE_NP_DSP_OPEN)).toBe("1");
    expect(q("signal-path-card")).not.toBeNull();
    for (const m of [...CORE_DSP_MODULES, ...EXTRA_DSP_MODULES]) {
      expect(q(`cover-quick-mod-${m.id}`), m.id).not.toBeNull();
    }
    // nyitva a részletes jelút-kártya mutatja a jelutat: az egysoros változat nem ismétli meg
    expect(q("np-path-line")).toBeNull();

    // Újramountolásnál visszaolvassa a mentett nyitott állapotot
    await act(async () => root.unmount());
    root = createRoot(host);
    await renderNowPlaying();
    expect(q("btn-np-dsp-toggle")!.getAttribute("aria-expanded")).toBe("true");
    expect(q("signal-path-card")).not.toBeNull();

    // Sor-inspektor testid-paritás (3.2)
    for (const id of [
      "queue-panel",
      "btn-queue-shuffle",
      "btn-queue-repeat",
      "btn-queue-clear",
      "btn-queue-playlist-recent",
      "queue-row-0",
      "btn-queue-up-0",
      "btn-queue-down-0",
      "btn-queue-remove-0",
    ]) {
      expect(q(id), id).not.toBeNull();
    }

    // G1: amíg szól valami, a Most szól nézetben a lejátszósáv nem ismétli a borítót, a címet, a formátumot és az
    // előadót (a színpadon vannak nagyban); szám nélkül visszakerülnek (a „Folytatás a sorból” ott van)
    for (const id of ["player-art-btn", "player-title", "player-fmt-badge", "player-subtitle"]) {
      expect(q(id), id).toBeNull();
    }
    await act(async () => {
      usePlayerStore.setState((s) => ({ media: { ...s.media, available: false, title: "" } }));
    });
    for (const id of ["player-art-btn", "player-title", "player-subtitle"]) expect(q(id), id).not.toBeNull();

    // Lejátszósáv testid-paritás (3.2)
    for (const id of [
      "player-shuffle",
      "player-prev",
      "player-play",
      "player-next",
      "player-stop",
      "player-repeat",
      "player-queue-btn",
      "player-pos",
      "player-seek",
      "player-dur",
      "player-volume-box",
      "player-mute",
      "player-volume-slider",
      "player-volume-pct",
    ]) {
      expect(q(id), id).not.toBeNull();
    }
  });

  it("a DSP-kártya kapcsolói a valódi set_module_<id> motorüzeneteket küldik (Mono és Autogain is), offline tiltva vannak", async () => {
    const send = vi.spyOn(wsSession, "sendEngineMessage").mockReturnValue(true);
    localStorage.setItem(STORAGE_NP_DSP_OPEN, "1");
    await renderNowPlaying();

    // Mono és Autogain + EQ bekapcsolása
    for (const id of ["mono", "autogain", "eq"] as const) {
      const btn = host.querySelector<HTMLButtonElement>(`[data-testid="cover-quick-mod-${id}"]`)!;
      expect(btn.disabled).toBe(false);
      await act(async () => btn.click());
      expect(send).toHaveBeenCalledWith({ type: `set_module_${id}`, val: 1 });
    }

    // Offline állapotban mind a 8 kapcsoló le van tiltva, kattintásra nem küld üzenetet
    send.mockClear();
    await act(async () => {
      useAppStore.setState({ connectionPhase: "disconnected" });
    });
    for (const m of [...CORE_DSP_MODULES, ...EXTRA_DSP_MODULES]) {
      const btn = host.querySelector<HTMLButtonElement>(`[data-testid="cover-quick-mod-${m.id}"]`)!;
      expect(btn.disabled, `${m.id} offline disabled`).toBe(true);
    }
    expect(send).not.toHaveBeenCalled();
  });

  it("közös Bitpontos/Élő/Offline segédfüggvény: DSP-kártya fejléce és beágyazott SignalPathCard mindig azonos; streamelt hangnál SOHA nem bitpontos", async () => {
    // Tiszta függvény minden ága
    expect(computeSignalBadge(false, false, true)).toEqual({ kind: "offline", i18nKey: "sig.offline", isBitperfect: false });
    expect(computeSignalBadge(true, false, true)).toEqual({ kind: "bitperfect", i18nKey: "sig.bitperfect", isBitperfect: true });
    expect(computeSignalBadge(true, false, false)).toEqual({ kind: "live", i18nKey: "sig.live", isBitperfect: false });
    expect(computeSignalBadge(true, true, true)).toEqual({ kind: "live", i18nKey: "sig.live", isBitperfect: false });

    localStorage.setItem(STORAGE_NP_DSP_OPEN, "1");
    await renderNowPlaying();

    // G1: nyitva a jelút-kártya jelvénye, csukva a sáv jelvénye látszik (egyszerre csak az egyik): a kettő
    // ugyanabból a számításból jön, ezért mindkét állapotban ugyanazt kell mutatnia
    const el = (id: string) => host.querySelector<HTMLElement>(`[data-testid="${id}"]`);
    const toggle = () => act(async () => el("btn-np-dsp-toggle")!.click());
    const checkSync = async (expectedKind: string) => {
      const sigBadge = el("signal-path-badge")!;
      expect(el("np-dsp-state-badge")).toBeNull();
      expect(sigBadge.getAttribute("data-signal-kind")).toBe(expectedKind);
      const sigText = sigBadge.textContent;
      await toggle();
      const dspBadge = el("np-dsp-state-badge")!;
      expect(el("signal-path-badge")).toBeNull();
      expect(dspBadge.getAttribute("data-signal-kind")).toBe(expectedKind);
      expect(dspBadge.textContent).toBe(sigText);
      await toggle();
    };

    // 1. Helyi bitpontos
    await checkSync("bitperfect");

    // 2. Streamelt hang, még akkor is ha path.transparent === true → SOHA nem bitpontos!
    await act(async () => {
      useStreamerStore.setState({
        target: { kind: "dlna", id: "tv1", name: "Nappali TV", status: "playing", fixedVolume: false, volume: 0.5, muted: false } as never,
      });
    });
    await checkSync("live");
    expect(host.querySelector('[data-testid="cover-streamer-note"]')).not.toBeNull();

    // 3. Offline
    await act(async () => {
      useAppStore.setState({ connectionPhase: "disconnected" });
    });
    await checkSync("offline");
  });

  it("1d két maradéka: nincs „5.0 β” jelvény, a valódi motorverzió a jelvény title-jében van, és a teljes gépnév title-ben németül is", async () => {
    await act(async () => {
      useAppStore.setState({ lang: "de", engineVersion: "5.2.1" });
      useTopbarStore.setState({ tier: 2 });
    });
    await renderNowPlaying();

    expect(host.querySelector(".e2-beta-badge")).toBeNull();
    expect(host.querySelector(".e2-brand")?.textContent).not.toContain("β");
    const status = host.querySelector<HTMLElement>('[data-testid="engine-status"]')!;
    expect(status.getAttribute("title")).toContain("Engine v5.2.1");
    expect(status.getAttribute("title")).not.toContain("β");
    expect(status.getAttribute("aria-label")).toContain("Engine v5.2.1");

    const targetSelect = host.querySelector<HTMLSelectElement>('[data-testid="select-target-machine"]')!;
    expect(targetSelect.getAttribute("title")).toBe("Dieses Gerät");
  });

  it("CSS-szerződés: nincs filter: blur / backdrop-filter; van @supports (container-type: size) tartalék; R6 háttér alacsony grafikánál rejtett", () => {
    const appCss = fs.readFileSync(path.resolve(process.cwd(), "src/styles/app.css"), "utf8");
    const cssNoComments = appCss.replace(/\/\*[\s\S]*?\*\//g, "");

    // R6: filter: blur és backdrop-filter sehol
    expect(cssNoComments).not.toMatch(/backdrop-filter\s*:/);
    expect(cssNoComments).not.toMatch(/filter\s*:\s*[^;]*blur\(/);

    // Tartalék @supports előtt: nem esik össze 0 px-re és nem lóg le alul
    const supportsIdx = cssNoComments.indexOf("@supports (container-type: size)");
    expect(supportsIdx).toBeGreaterThan(0);
    const beforeSupports = cssNoComments.slice(0, supportsIdx);
    expect(beforeSupports).toMatch(/\.aq-np-cover-card[\s\S]*--np-cover-w:\s*clamp\(/);
    expect(beforeSupports).toMatch(/:root\[data-dock="bottom"\][\s\S]*\.aq-np-cover-card[\s\S]*--np-cover-w:\s*clamp\(/);

    // Modern ág: 2D container-type: size; G1: egy kártya, fent a borító és a cím (a maradék hely), alul a DSP-sáv
    const afterSupports = cssNoComments.slice(supportsIdx);
    expect(afterSupports).toMatch(/container-type:\s*size/);
    expect(beforeSupports).toMatch(/\.aq-np-bento\s*\{[^}]*grid-template-rows:\s*minmax\(0,\s*1fr\)\s+auto/);

    // A DSP-sáv a tartalmához igazodik (nem nyúlik a teljes színpadmagasságra), és magasságkorlátja van
    const dspCardBlocks = [...cssNoComments.matchAll(/\.aq-np-dsp-card\s*\{[^}]*\}/g)].map((m) => m[0]);
    expect(dspCardBlocks.length).toBeGreaterThan(0);
    for (const block of dspCardBlocks) expect(block).not.toMatch(/align-self:\s*stretch/);
    expect(dspCardBlocks.some((b) => /max-height:/.test(b))).toBe(true);
    // G1: a kapcsolók halkak: nincs kitöltött (színátmenetes) bekapcsolt állapot
    expect(cssNoComments).not.toMatch(/\.aq-np-tile\[aria-pressed="true"\]\s*\{[^}]*(gradient|background)/);
    expect(cssNoComments).toMatch(/\.aq-np-dsp-mods\s*\{[^}]*\}/);
    expect(cssNoComments.match(/\.aq-np-dsp-mods\s*\{[^}]*\}/)![0]).not.toMatch(/margin-top:\s*auto/);

    // 5.2.1: nagyobb borító: a szélességarány 56%, a felső korlát 760 px, a DSP-kártya mellette legalább ~360 px marad
    expect(afterSupports).not.toMatch(/--np-cover-max-w:[^;]*\b480px/);
    expect(afterSupports).not.toMatch(/--np-cover-max-w:[^;]*\b500px/);
    const coverMaxW = [...afterSupports.matchAll(/--np-cover-max-w:\s*min\(([^;]*)\);/g)].map((m) => m[1]!);
    expect(coverMaxW.some((v) => v.includes("56cqw") && v.includes("760px") && v.includes("372px"))).toBe(true);
    // Alacsony grafikánál a borítóháttér rejtett
    expect(cssNoComments).toMatch(/:root\[data-gfx="low"\]\s+\.aq-np-backdrop[\s\S]*display:\s*none\s*!important/);
  });
});
