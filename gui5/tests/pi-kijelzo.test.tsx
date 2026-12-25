/**
 * Kis kijelző (Pi) nézet, 1. lépés (terv-pi-kis-kijelzo-2026-12-21): a nézetválasztás döntése, a paraméterezhető
 * elrendezés, és a valódi PiShell a valódi tárakkal; a motor felé küldött üzeneteket a sendEngineMessage elfogásával
 * ellenőrzi.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { PiShell, PI_REVEAL_MS } from "@/shell/pi/PiShell";
import { useNativeFullscreenSync } from "@/shell/pi/useNativeFullscreenSync";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePiStore } from "@/store/piStore";
import { usePlayerStore } from "@/store/playerStore";
import {
  isSmallScreen,
  readUrlDisplayMode,
  resolveDisplayMode,
  STORAGE_DISPLAY_MODE,
} from "@/utils/displayMode";
import {
  applyPreset,
  DEFAULT_PI_LAYOUT,
  parsePiLayout,
  presetOf,
  stepMachine,
  STORAGE_PI_LAYOUT,
} from "@/utils/piLayout";
import type { ClientMessage } from "@/ws/protocol";
import { setNativeFullscreen } from "@/ws/nativeBridge";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

describe("Pi-nézet: mikor kapcsol be (resolveDisplayMode)", () => {
  const auto = (w: number, h: number, urlMode: "pi" | "desktop" | null = null) =>
    resolveDisplayMode({ pref: "auto", urlMode, screenW: w, screenH: h });

  it("800×480 és a hasonló kis kijelzők: Pi; fekvő és álló helyzetben is", () => {
    expect(auto(800, 480)).toBe("pi");
    expect(auto(854, 480)).toBe("pi");
    expect(auto(819, 480)).toBe("pi");
    expect(auto(480, 800)).toBe("pi");
    expect(auto(900, 540)).toBe("pi");
  });

  it("asztali képernyő: asztali, akármilyen keskeny az ablak (a döntés a fizikai képernyőből jön)", () => {
    expect(auto(1280, 720)).toBe("desktop");
    expect(auto(1920, 1080)).toBe("desktop");
    expect(auto(1024, 600)).toBe("desktop");
    expect(auto(901, 540)).toBe("desktop");
    expect(auto(900, 541)).toBe("desktop");
    // ismeretlen képernyőméret: nem vált
    expect(auto(0, 0)).toBe("desktop");
    expect(isSmallScreen(Number.NaN, 480)).toBe(false);
  });

  it("?mode=pi nagy képernyőn is Pi; ?mode=desktop kis képernyőn asztali", () => {
    expect(readUrlDisplayMode("?mode=pi&cursor=none")).toBe("pi");
    expect(readUrlDisplayMode("?mode=desktop")).toBe("desktop");
    expect(readUrlDisplayMode("?mode=xyz")).toBeNull();
    expect(auto(1920, 1080, "pi")).toBe("pi");
    expect(auto(800, 480, "desktop")).toBe("desktop");
  });

  it("a kézi választás mindent felülír (az URL-t és a képernyőt is)", () => {
    expect(resolveDisplayMode({ pref: "desktop", urlMode: "pi", screenW: 800, screenH: 480 })).toBe("desktop");
    expect(resolveDisplayMode({ pref: "pi", urlMode: null, screenW: 1920, screenH: 1080 })).toBe("pi");
    expect(resolveDisplayMode({ pref: "pi", urlMode: "desktop", screenW: 1920, screenH: 1080 })).toBe("pi");
  });
});

describe("Pi-nézet: paraméterezhető elrendezés (utils/piLayout.ts)", () => {
  it("előre megadott elrendezések, és az eltérő kombináció „egyéni”", () => {
    expect(presetOf(DEFAULT_PI_LAYOUT)).toBe("full");
    const machineOnly = applyPreset(DEFAULT_PI_LAYOUT, "machine");
    expect(machineOnly).toMatchObject({ cover: false, titles: false, status: false, dbfs: false, controls: false });
    expect(presetOf(machineOnly)).toBe("machine");
    expect(presetOf(applyPreset(DEFAULT_PI_LAYOUT, "machineControls"))).toBe("machineControls");
    expect(presetOf({ ...DEFAULT_PI_LAYOUT, dbfs: false })).toBe("custom");
    // az elrendezés nem viszi el a választott gépet
    expect(applyPreset({ ...DEFAULT_PI_LAYOUT, machine: "tt" }, "machine").machine).toBe("tt");
  });

  it("a mentett tartalom ellenőrzött: hibás JSON, idegen gép, hiányzó mező", () => {
    expect(parsePiLayout("{nem json")).toEqual(DEFAULT_PI_LAYOUT);
    expect(parsePiLayout(JSON.stringify({ machine: "led", cover: "igen" }))).toEqual(DEFAULT_PI_LAYOUT);
    expect(parsePiLayout(JSON.stringify({ machine: "reel", controls: false }))).toEqual({
      ...DEFAULT_PI_LAYOUT,
      machine: "reel",
      controls: false,
    });
  });

  it("gépléptetés körbe: VU → Orsós → Lemez → VU", () => {
    expect(stepMachine("vu", 1)).toBe("reel");
    expect(stepMachine("reel", 1)).toBe("tt");
    expect(stepMachine("tt", 1)).toBe("vu");
    expect(stepMachine("vu", -1)).toBe("tt");
  });
});

describe("PiShell (valódi keret, valódi tárak)", () => {
  let container: HTMLDivElement;
  let root: Root;
  let sent: ClientMessage[];

  beforeAll(() => {
    const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(code, sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  });

  beforeEach(() => {
    vi.useFakeTimers();
    localStorage.clear();
    sent = [];
    vi.spyOn(wsSession, "sendEngineMessage").mockImplementation((m) => {
      sent.push(m);
      return true;
    });
    vi.spyOn(wsSession, "subscribeSpectrum").mockImplementation(() => () => {});
    vi.spyOn(window, "requestAnimationFrame").mockImplementation(() => 1);
    vi.spyOn(window, "cancelAnimationFrame").mockImplementation(() => {});
    useAppStore.setState({ lang: "hu", connectionPhase: "connected", occluded: false, displayMode: "pi", displayModePref: "auto" });
    useDspStore.setState({ analogStyles: { reel: "metal", tt: "metal", vu: "card", led: "card" } });
    usePiStore.getState().reload();
    usePlayerStore.setState({
      queueCount: 0,
      mediaArtUrl: "data:image/png;base64,iVBORw0KGgo=",
      media: {
        ...usePlayerStore.getState().media,
        available: true,
        live: false,
        app: "Aqulify",
        title: "Éjszakai utazás",
        artist: "Kovács Bence Trió",
        album: "Csendes terek",
        playing: true,
        position: 134,
        positionAtMs: Date.now(),
        duration: 342,
        fmt: { rate: 96000, bits: 24 },
        can: { play: true, pause: true, previous: true, next: true, seek: true },
      },
    });
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    act(() => root.render(<PiShell />));
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    vi.useRealTimers();
    vi.restoreAllMocks();
  });

  const q = (id: string) => document.querySelector<HTMLElement>(`[data-testid="${id}"]`);
  const click = (id: string) => act(() => q(id)!.click());
  const media = () => sent.filter((m) => m.type === "media").map((m) => (m as { action: string }).action);
  const pointer = (el: HTMLElement, type: string, x: number, y = 100) =>
    act(() => {
      el.dispatchEvent(new MouseEvent(type, { bubbles: true, clientX: x, clientY: y }));
    });

  it("„Teljes”: borító, cím és előadó, a három gép, állapotsor, vezérlők; nincs Támogatás gomb", () => {
    expect(q("pi-shell")!.dataset.preset).toBe("full");
    expect(q("pi-cover")!.querySelector("img")).not.toBeNull();
    expect(q("pi-title")!.textContent).toBe("Éjszakai utazás");
    expect(q("pi-subtitle")!.textContent).toBe("Kovács Bence Trió · Csendes terek");
    expect(["vu", "reel", "tt"].map((m) => q(`pi-machine-${m}`)!.textContent)).toEqual(["VU", "Orsós", "Lemez"]);
    expect(q("pi-machine-vu")!.getAttribute("aria-pressed")).toBe("true");
    expect(q("pi-status")!.textContent).toBe("Csatlakozva · 24 bit / 96 kHz");
    expect(q("pi-pos")!.textContent).toBe("2:14");
    expect(q("pi-dur")!.textContent).toBe("5:42");
    expect(q("analog-drawing")!.dataset.machine).toBe("vu");
    expect(q("analog-readout")).not.toBeNull();
    expect(q("btn-open-support")).toBeNull();
    expect(document.querySelector(".aq-support")).toBeNull();
    expect(document.documentElement.getAttribute("data-display")).toBe("pi");
  });

  it("médiavezérlők: meglévő `media` üzenetek (pause / previous / next / stop / seek)", () => {
    click("pi-play");
    click("pi-prev");
    click("pi-next");
    click("pi-stop");
    expect(media()).toEqual(["pause", "previous", "next", "stop"]);
    const seek = q("pi-seek") as HTMLInputElement;
    act(() => {
      const setter = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!;
      setter.call(seek, "200");
      seek.dispatchEvent(new Event("input", { bubbles: true }));
      seek.dispatchEvent(new MouseEvent("mouseup", { bubbles: true }));
    });
    const seekMsg = sent.find((m) => m.type === "media" && (m as { action: string }).action === "seek") as
      | { position: number }
      | undefined;
    expect(seekMsg?.position).toBe(200);
  });

  it("gépváltás gombbal és oldalirányú elhúzással; a választás megmarad", () => {
    click("pi-machine-tt");
    expect(q("analog-drawing")!.dataset.machine).toBe("tt");
    expect(JSON.parse(localStorage.getItem(STORAGE_PI_LAYOUT)!).machine).toBe("tt");
    const card = q("pi-machine-card")!;
    // balra húzás: következő (Lemez → VU)
    pointer(card, "pointerdown", 400);
    pointer(card, "pointerup", 300);
    expect(q("analog-drawing")!.dataset.machine).toBe("vu");
    // jobbra húzás: előző (VU → Lemez)
    pointer(card, "pointerdown", 300);
    pointer(card, "pointerup", 400);
    expect(q("analog-drawing")!.dataset.machine).toBe("tt");
    // túl rövid vagy túl függőleges mozdulat nem vált
    pointer(card, "pointerdown", 300);
    pointer(card, "pointerup", 340);
    pointer(card, "pointerdown", 300, 100);
    act(() => {
      card.dispatchEvent(new MouseEvent("pointerup", { bubbles: true, clientX: 370, clientY: 220 }));
    });
    expect(q("analog-drawing")!.dataset.machine).toBe("tt");
  });

  it("„Asztali” gomb: azonnal asztali nézet, és a választás a tárban marad", () => {
    click("pi-desktop-btn");
    expect(useAppStore.getState().displayMode).toBe("desktop");
    expect(useAppStore.getState().displayModePref).toBe("desktop");
    expect(localStorage.getItem(STORAGE_DISPLAY_MODE)).toBe("desktop");
  });

  it("„Csak gép”: borító, cím, állapot, dBFS és vezérlők nélkül; egy érintés megmutatja, majd eltűnik", () => {
    click("pi-settings-btn");
    expect(q("pi-settings")).not.toBeNull();
    click("pi-preset-machine");
    click("pi-settings-close");
    // a bezárás után a sáv még látszik (6 s), utána eltűnik
    act(() => vi.advanceTimersByTime(PI_REVEAL_MS + 10));
    expect(q("pi-shell")!.dataset.preset).toBe("machine");
    expect(q("pi-cover-card")).toBeNull();
    expect(q("pi-titles")).toBeNull();
    expect(q("pi-status")).toBeNull();
    expect(q("pi-bar")).toBeNull();
    expect(q("pi-machine-vu")).toBeNull();
    expect(q("analog-readout")).toBeNull();
    expect(q("analog-drawing")).not.toBeNull();

    const card = q("pi-machine-card")!;
    pointer(card, "pointerdown", 300);
    pointer(card, "pointerup", 302);
    expect(q("pi-bar")).not.toBeNull();
    expect(q("pi-desktop-btn")).not.toBeNull();
    expect(q("pi-machine-vu")).not.toBeNull();
    act(() => vi.advanceTimersByTime(PI_REVEAL_MS + 10));
    expect(q("pi-bar")).toBeNull();
  });

  it("elemenkénti kapcsolók: a dBFS ki, a borító ki → „egyéni”, a cím a gép kártyájára kerül", () => {
    click("pi-settings-btn");
    // Az app jelölőnégyzet-stílusa (accent-accent = var(--accent)), nem a böngésző kék alapja; a felirat is kattintható.
    for (const el of ["cover", "titles", "status", "dbfs", "controls"]) {
      const box = q(`pi-el-${el}`)!;
      expect(box.classList.contains("accent-accent")).toBe(true);
      expect(box.closest("label.aq-pi-check")).not.toBeNull();
    }
    act(() => q("pi-el-dbfs")!.click());
    act(() => q("pi-el-cover")!.click());
    expect(q("pi-preset-custom")).not.toBeNull(); // borító ki + dBFS ki: egyik előre megadott sem → egyéni
    click("pi-settings-close");
    expect(usePiStore.getState().layout).toMatchObject({ cover: false, dbfs: false, titles: true, controls: true });
    expect(q("pi-shell")!.dataset.preset).toBe("custom");
    expect(q("pi-cover-card")).toBeNull();
    expect(q("pi-machine-card")!.querySelector('[data-testid="pi-title"]')!.textContent).toBe("Éjszakai utazás");
    expect(q("analog-readout")).toBeNull();
    expect(JSON.parse(localStorage.getItem(STORAGE_PI_LAYOUT)!)).toMatchObject({ cover: false, dbfs: false });
  });

  it("érintési célpontok: a vezérlők a 48 px-es Pi-osztályt kapják", () => {
    for (const id of ["pi-prev", "pi-play", "pi-next", "pi-stop", "pi-settings-btn", "pi-desktop-btn"]) {
      expect(q(id)!.classList.contains("aq-pi-ctl"), id).toBe(true);
    }
    expect(q("pi-machine-vu")!.parentElement!.classList.contains("aq-pi-seg")).toBe(true);
    const css = fs.readFileSync(path.resolve(process.cwd(), "src/styles/pi-shell.css"), "utf8");
    expect(css).toMatch(/\.aq-btn\.aq-pi-ctl\s*\{[^}]*min-height:\s*48px/);
    // a fém stílus a kiválasztott szegmenst scale(0.981)-re kicsinyíti: 50 px × 0,981 ≈ 49 px ≥ 48 px
    expect(css).toMatch(/\.aq-seg\.aq-pi-seg > button\s*\{[^}]*height:\s*50px/);
  });
});

describe("Pi-ablak (2. lépés): a linuxos ablak teljes képernyője követi a nézetet", () => {
  let host: HTMLDivElement;
  let root: Root;
  let calls: boolean[];

  function Probe() {
    useNativeFullscreenSync();
    return null;
  }

  beforeEach(() => {
    localStorage.clear();
    calls = [];
    window.aetherSetFullscreen = (on: boolean) => {
      calls.push(on);
    };
    host = document.createElement("div");
    document.body.appendChild(host);
    root = createRoot(host);
  });

  afterEach(() => {
    act(() => root.unmount());
    host.remove();
    delete window.aetherSetFullscreen;
    localStorage.clear();
  });

  it("induláskor és minden nézetváltáskor szól a natív hídnak: Asztali → ki, Pi → be", () => {
    act(() => useAppStore.getState().setDisplayModePref("pi"));
    act(() => root.render(<Probe />));
    expect(calls).toEqual([true]);
    act(() => useAppStore.getState().setDisplayModePref("desktop"));
    expect(calls).toEqual([true, false]);
    act(() => useAppStore.getState().setDisplayModePref("pi"));
    expect(calls).toEqual([true, false, true]);
  });

  it("híd nélkül (Windows, macOS, böngésző) nem dob hibát", () => {
    delete window.aetherSetFullscreen;
    expect(() => setNativeFullscreen(false)).not.toThrow();
    act(() => root.render(<Probe />));
  });

  it("a natív oldal valóban köti az aetherSetFullscreen hidat (src/aether_gui_linux.cpp)", () => {
    const src = fs.readFileSync(path.resolve(process.cwd(), "../src/aether_gui_linux.cpp"), "utf8");
    expect(src).toMatch(/w\.bind\("aetherSetFullscreen"/);
  });
});

describe("Pi-nézet: gépváltás a motorral (pi_display / set_display)", () => {
  let host: HTMLDivElement;
  let root: Root;
  let sent: ClientMessage[];

  beforeAll(() => {
    const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(code, sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  });

  beforeEach(() => {
    vi.useFakeTimers();
    localStorage.clear();
    sent = [];
    vi.spyOn(wsSession, "sendEngineMessage").mockImplementation((m) => {
      sent.push(m);
      return true;
    });
    vi.spyOn(wsSession, "subscribeSpectrum").mockImplementation(() => () => {});
    vi.spyOn(window, "requestAnimationFrame").mockImplementation(() => 1);
    vi.spyOn(window, "cancelAnimationFrame").mockImplementation(() => {});
    useAppStore.setState({
      lang: "hu",
      connectionPhase: "connected",
      engineState: null,
      occluded: false,
      displayMode: "pi",
      displayModePref: "auto",
    });
    useDspStore.setState({ analogStyles: { reel: "metal", tt: "metal", vu: "card", led: "card" } });
    usePiStore.getState().reload();
    host = document.createElement("div");
    document.body.appendChild(host);
    root = createRoot(host);
  });

  afterEach(() => {
    act(() => root.unmount());
    host.remove();
    vi.useRealTimers();
    vi.restoreAllMocks();
  });

  const displayMsgs = () => sent.filter((m) => m.type === "set_display");
  const click = (id: string) => act(() => document.querySelector<HTMLElement>(`[data-testid="${id}"]`)!.click());

  it("régi motor (nincs pi_display képesség): nem küld set_display-t, minden a mai marad", () => {
    act(() => root.render(<PiShell />));
    act(() =>
      usePiStore.getState().ingestServerMessage({
        type: "state",
        caps: ["library"],
        display: { pi: true, pi_machine: "tt" },
      })
    );
    click("pi-machine-reel");
    expect(usePiStore.getState().layout.machine).toBe("reel");
    expect(displayMsgs()).toEqual([]);
  });

  it("bejelentkezés, eltűnés és visszhangmentes távoli váltás", () => {
    act(() => root.render(<PiShell />));
    // Első state: a motor tudja a pi_display-t, korábban más gép volt -> a Pi sajátja ("vu") érvényes
    act(() =>
      usePiStore.getState().ingestServerMessage({
        type: "state",
        caps: ["pi_display"],
        display: { pi: false },
      })
    );
    expect(displayMsgs()).toEqual([{ type: "set_display", pi: true, pi_machine: "vu" }]);
    expect(usePiStore.getState().layout.machine).toBe("vu");

    // A motor visszaigazolja a bejelentkezést -> nincs új kérés
    sent = [];
    act(() =>
      usePiStore.getState().ingestServerMessage({
        type: "state",
        caps: ["pi_display"],
        display: { pi: true, pi_machine: "vu" },
      })
    );
    expect(displayMsgs()).toEqual([]);

    // Telefonról érkezik gépváltás ("reel") -> alkalmazza a setMachine úton, és NEM küld vissza kérést
    act(() =>
      usePiStore.getState().ingestServerMessage({
        type: "state",
        caps: ["pi_display"],
        display: { pi: true, pi_machine: "reel" },
      })
    );
    expect(usePiStore.getState().layout.machine).toBe("reel");
    expect(document.querySelector<HTMLElement>('[data-testid="analog-drawing"]')!.dataset.machine).toBe("reel");
    expect(displayMsgs()).toEqual([]);

    // Pi-nézet eltűnése -> pi: false
    act(() => root.unmount());
    expect(displayMsgs()).toEqual([{ type: "set_display", pi: false }]);
  });

  it("gyors egymás utáni váltás: az utolsó érvényes, nincs oda-vissza ugrálás", () => {
    act(() => root.render(<PiShell />));
    act(() =>
      usePiStore.getState().ingestServerMessage({
        type: "state",
        caps: ["pi_display"],
        display: { pi: false },
      })
    );
    act(() =>
      usePiStore.getState().ingestServerMessage({
        type: "state",
        caps: ["pi_display"],
        display: { pi: true, pi_machine: "vu" },
      })
    );
    sent = [];

    // Gyorsan: vu -> reel -> tt
    click("pi-machine-reel");
    click("pi-machine-tt");
    expect(displayMsgs()).toEqual([
      { type: "set_display", pi_machine: "reel" },
      { type: "set_display", pi_machine: "tt" },
    ]);
    expect(usePiStore.getState().layout.machine).toBe("tt");

    // Közbenső szerver-válasz ("reel") nem ugratja vissza
    act(() =>
      usePiStore.getState().ingestServerMessage({
        type: "state",
        caps: ["pi_display"],
        display: { pi: true, pi_machine: "reel" },
      })
    );
    expect(usePiStore.getState().layout.machine).toBe("tt");

    // Utolsó válasz ("tt") visszaigazolja, nincs visszhang
    sent = [];
    act(() =>
      usePiStore.getState().ingestServerMessage({
        type: "state",
        caps: ["pi_display"],
        display: { pi: true, pi_machine: "tt" },
      })
    );
    expect(usePiStore.getState().layout.machine).toBe("tt");
    expect(displayMsgs()).toEqual([]);

    // Ezután egy távoli váltás ("vu") gond nélkül alkalmazódik
    act(() =>
      usePiStore.getState().ingestServerMessage({
        type: "state",
        caps: ["pi_display"],
        display: { pi: true, pi_machine: "vu" },
      })
    );
    expect(usePiStore.getState().layout.machine).toBe("vu");
    expect(displayMsgs()).toEqual([]);
  });

  it("újracsatlakozáskor újra elküldi a pi: true-t a mostani gépével", () => {
    act(() => root.render(<PiShell />));
    act(() =>
      usePiStore.getState().ingestServerMessage({
        type: "state",
        caps: ["pi_display"],
        display: { pi: false },
      })
    );
    act(() =>
      usePiStore.getState().ingestServerMessage({
        type: "state",
        caps: ["pi_display"],
        display: { pi: true, pi_machine: "vu" },
      })
    );
    click("pi-machine-tt");
    sent = [];

    // Kapcsolat megszakad, majd újracsatlakozik (a motoron közben más gép vagy pi:false)
    act(() => usePiStore.getState().onDisconnected());
    act(() =>
      usePiStore.getState().ingestServerMessage({
        type: "state",
        caps: ["pi_display"],
        display: { pi: false },
      })
    );
    expect(displayMsgs()).toEqual([{ type: "set_display", pi: true, pi_machine: "tt" }]);
    expect(usePiStore.getState().layout.machine).toBe("tt");
  });
});
