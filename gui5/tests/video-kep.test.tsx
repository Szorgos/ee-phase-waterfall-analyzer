// @vitest-environment jsdom
// A videó 2. köre, Kép lap (rajz: _eszkozok/rajzok-2026-12-29-video2/2-kep.png; mezők: video-2-kor-mezok-2026-12-29.md).
// A motor és az ablak válaszai itt kitaláltak: a mezőlista szerintiek, valódi motorral még nem futott.
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { useAppStore } from "@/store/appStore";
import { useKeysStore } from "@/store/keysStore";
import { bindNativeVideo, useVideoStore } from "@/store/videoStore";
import { buildNowPlayingViewSlots } from "@/views/NowPlayingView";
import type { ServerMessage, VideoStateMessage } from "@/ws/protocol";
import * as session from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;
const q = <E extends HTMLElement = HTMLElement>(id: string) => document.querySelector<E>(`[data-testid="${id}"]`);
const click = (id: string) => act(() => q(id)!.click());
const key = (k: string, target: EventTarget = window) => act(() => void target.dispatchEvent(new KeyboardEvent("keydown", { key: k, bubbles: true, cancelable: true })));
let sent: Array<Record<string, unknown>>, native: Array<Record<string, unknown>>;
let host: HTMLDivElement, root: Root, unbind: () => void;
const ingest = (m: Record<string, unknown>) => act(() => useVideoStore.getState().ingestServerMessage(m as unknown as ServerMessage));
const state = (extra: Partial<VideoStateMessage> = {}) =>
  ingest({ type: "video_state", host: true, ready: true, token: 7, status: "playing", playing: true, title: "Hajnali kompok", width: 1920, height: 816, tracks: [], settings: {}, ...extra });
const start = (extra: Partial<VideoStateMessage> = {}) => {
  ingest({ type: "video_open", token: 7, path: "/x.mkv" });
  state(extra);
  sent.length = 0;
  native.length = 0;
};
const event = (ev: Record<string, unknown>) => act(() => window.aqVideoEvent!(ev));
const slide = (id: string, v: number, end = true) =>
  act(() => {
    const el = q<HTMLInputElement>(id)!;
    el.dispatchEvent(new Event("pointerdown", { bubbles: true }));
    Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, String(v));
    el.dispatchEvent(new Event("input", { bubbles: true }));
    if (end) el.dispatchEvent(new Event("pointerup", { bubbles: true }));
  });
const sets = (k: string) => sent.filter((m) => m.type === "video_set" && m.key === k).map((m) => m.value);
const PIC = { features: ["picture", "crop", "compare"] };
const PAUSED = { ...PIC, status: "paused" as const, playing: false };
const fine = (extra: Partial<VideoStateMessage> = {}) => {
  start({ ...PIC, ...extra });
  click("btn-video-picture");
  click("btn-video-fine");
};
const compares = () => native.filter((n) => n.op === "compare");

beforeAll(() => {
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(fs.readFileSync(path.resolve(__dirname, "../../gui_i18n.js"), "utf8"), sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as typeof window.AQ_I18N;
});
beforeEach(() => {
  vi.useFakeTimers();
  localStorage.clear();
  useKeysStore.getState().resetAll();
  sent = [];
  native = [];
  vi.spyOn(session, "sendEngineMessage").mockImplementation((m) => {
    if (m.type !== "video_list") sent.push(m as unknown as Record<string, unknown>);
    return true;
  });
  window.aqVideoNative = vi.fn(async (r: Record<string, unknown>) => {
    native.push(r);
    return r.op === "init" ? { ready: true, mpv: "", decoders: [], screens: [], features: ["picture"] } : null;
  });
  window.aetherWindowFullscreen = vi.fn();
  vi.spyOn(HTMLElement.prototype, "getBoundingClientRect").mockReturnValue({ left: 100, top: 60, width: 800, height: 450, right: 900, bottom: 510, x: 100, y: 60, toJSON: () => "" } as DOMRect);
  useAppStore.setState({ lang: "hu", activeView: "cover", connectionPhase: "connected" });
  useVideoStore.setState({ engine: null, hereToken: 0, stoppedToken: 0, subtitle: "", fullscreen: false, compare: null, screens: [], screen: { id: "", name: "", live: false }, askScreen: null, lines: null });
  unbind = bindNativeVideo();
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
  act(() => root.render(buildNowPlayingViewSlots().stage as React.ReactElement));
});
afterEach(() => {
  act(() => root.unmount());
  unbind();
  host.remove();
  delete window.aqVideoNative;
  vi.useRealTimers();
  vi.restoreAllMocks();
});

describe("Kép lap, 2. kör", () => {
  it("régi motorral vagy ablakkal semmi új nem látszik; az ablak képességei a bejelentkezéssel mennek ki", async () => {
    start();
    click("btn-video-picture");
    for (const id of ["video-crop", "btn-video-fine"]) expect(q(id), id).toBeNull();
    expect(q("video-aspect-original")).not.toBeNull();
    key("e");
    expect(useVideoStore.getState().compare).toBeNull();
    await act(async () => {
      useVideoStore.getState().onConnected();
      await vi.advanceTimersByTimeAsync(0);
    });
    expect(sent.find((m) => m.type === "video_host")!.features).toEqual(["picture"]);
  });

  it("csíklevágás: kapcsol, és kiírja, hogy keres, illetve nincs mit levágni", () => {
    start(PIC);
    click("btn-video-picture");
    expect(q("video-crop")!.getAttribute("aria-checked")).toBe("false");
    click("video-crop");
    expect(sets("crop")).toEqual(["auto"]);
    expect(q("video-crop")!.getAttribute("aria-checked")).toBe("false");   // csak a visszajelzés után
    state({ ...PIC, settings: { crop: "auto" } });
    expect(q("video-crop")!.getAttribute("aria-checked")).toBe("true");
    expect(q("video-crop-state")!.textContent).toBe("A csíkok keresése…");
    state({ ...PIC, settings: { crop: "auto" }, crop: { w: 0 } });
    expect(q("video-crop-state")!.textContent).toBe("Ezen a filmen nincs levágható csík.");
    state({ ...PIC, settings: { crop: "auto" }, crop: { x: 0, y: 132, w: 1920, h: 816 } });
    expect(q("video-crop-state")).toBeNull();
    click("video-crop");
    expect(sets("crop")).toEqual(["auto", "off"]);
  });

  it("Kép finomítása: a csúszka húzás közben is küld, de ritkítva; elengedve a visszajelzett érték látszik", () => {
    fine({ settings: { brightness: 4, gamma: 1 } });
    expect(q("video-brightness-value")!.textContent).toBe("+4");
    expect(q("video-gamma-value")!.textContent).toBe("1,00");
    slide("video-brightness", 10, false);
    slide("video-brightness", 11, false);
    slide("video-brightness", 12, false);
    expect(sets("brightness")).toEqual([10]);
    expect(q("video-brightness-value")!.textContent).toBe("+12");
    act(() => void vi.advanceTimersByTime(100));
    expect(sets("brightness")).toEqual([10, 12]);
    slide("video-brightness", 13);
    expect(sets("brightness").at(-1)).toBe(13);
    state({ ...PIC, settings: { brightness: 13 } });
    expect(q("video-brightness-value")!.textContent).toBe("+13");
    // ha a motor mást jelez vissza (vagy nem válaszol), az övé látszik
    slide("video-contrast", 30);
    act(() => void vi.advanceTimersByTime(1100));
    expect(q("video-contrast-value")!.textContent).toBe("0");
    slide("video-gamma", -1);
    slide("video-gamma", 1);
    expect(sets("gamma")).toEqual(expect.arrayContaining([0.5, 2]));
  });

  it("a Visszaállítás csak az eltérőket küldi; a megjegyzés külön kapcsoló; vissza a Kép lapra", () => {
    fine({ settings: { contrast: 12, gamma: 1.2 } });
    click("btn-video-fine-reset");
    expect(sent.filter((m) => m.type === "video_set").map((m) => [m.key, m.value])).toEqual([["contrast", 0], ["gamma", 1]]);
    click("video-keep-picture");
    expect(sets("keepPicture")).toEqual([true]);
    state({ ...PIC, settings: {} });
    expect(q<HTMLButtonElement>("btn-video-fine-reset")!.disabled).toBe(true);
    click("btn-video-back");
    expect(q("video-panel-picture")).not.toBeNull();
    click("btn-video-picture");
    expect(q("video-panel-picture")).toBeNull();
  });

  it("a régi felvétel javítása csak a repair képességgel látszik (a következő kiadásé)", () => {
    fine();
    for (const id of ["video-repair", "video-sharpness", "btn-video-fine-more"]) expect(q(id), id).toBeNull();
    state({ features: [...PIC.features, "repair"], settings: { denoise: 60, deband: 40 } });
    expect(q("video-repair-value")!.textContent).toBe("50 %");
    expect(q("video-gamma")).toBeNull();
    slide("video-repair", 55);
    expect([sets("denoise"), sets("deband")]).toEqual([[55], [55]]);
    click("btn-video-fine-more");
    for (const id of ["video-gamma", "video-sharpness", "video-denoise", "video-deband"]) expect(q(id), id).not.toBeNull();
    state({ features: [...PIC.features, "repair"], repairOff: true });
    expect(document.body.textContent).toContain("A kép javítása kikapcsolt, mert a gép nem bírta.");
  });
});

describe("Hangsáv lap, 2. kör", () => {
  const AUDIO = { aid: 1, tracks: [{ id: 1, kind: "audio" as const, lang: "hun", channels: 2 }] };
  it("régi motorral a lap a mai: nincs éjszakai mód és kinyitható rész, a hangeltolás elöl van", () => {
    start(AUDIO);
    click("btn-video-audio");
    for (const id of ["video-night", "btn-video-audio-more", "video-channels-stereo"]) expect(q(id), id).toBeNull();
    expect(q("video-audiodelay-value")).not.toBeNull();
    key("n");
    expect(sent).toEqual([]);
  });

  it("éjszakai mód: a prefs a mérce, a lapon és az N billentyűvel is vált", () => {
    start({ ...AUDIO, features: ["night"], prefs: { night: false } });
    click("btn-video-audio");
    expect(q("video-night")!.textContent).toContain("KI");
    click("video-night");
    expect(sets("night")).toEqual([true]);
    expect(q("video-night")!.getAttribute("aria-checked")).toBe("false");
    state({ ...AUDIO, features: ["night"], prefs: { night: true } });
    expect(q("video-night")!.getAttribute("aria-checked")).toBe("true");
    click("btn-video-audio");
    key("n");
    expect(sets("night")).toEqual([true, false]);
  });

  it("csatornák: csak egy- és kétcsatornás hangnál, a kinyitható részben; ott van a hangeltolás is", () => {
    const f = { features: ["night", "channels"] };
    start({ ...AUDIO, ...f, settings: { channels: "swap", audioDelayMs: 150 } });
    click("btn-video-audio");
    expect(q("video-audiodelay-value")).toBeNull();
    click("btn-video-audio-more");
    expect(q("video-channels-swap")!.getAttribute("aria-checked")).toBe("true");
    click("video-channels-left");
    expect(sets("channels")).toEqual(["left"]);
    expect(q("video-audiodelay-value")!.textContent).toBe("+0,15");
    click("video-audiodelay-plus");
    click("video-audiodelay-reset");
    expect(sets("audioDelayMs")).toEqual([200, 0]);
    expect(q("video-downmix")).toBeNull();
    state({ ...f, aid: 1, tracks: [{ id: 1, kind: "audio", lang: "hun", channels: 6 }], settings: {} });
    expect(q("video-channels-stereo")).toBeNull();
    expect(q("video-downmix")).not.toBeNull();
    expect(q("video-speech")).not.toBeNull();
  });
});

describe("Előtte / Utána vonal", () => {
  it("szünetet kér, megvárja, csak utána kéri az ablakot; a lap bezárása folytatja a filmet", () => {
    fine();
    expect(q("video-panel-fine")!.textContent).toContain("A vonalhoz a film megáll.");
    click("video-compare");
    expect(sent).toEqual([{ type: "media", action: "pause" }]);
    expect(compares()).toEqual([]);
    state(PIC);   // még megy
    expect(compares()).toEqual([]);
    state(PAUSED);
    expect(compares()).toEqual([{ op: "compare", on: true, x: 0.4 }]);
    expect(q("video-compare-line")).toBeNull();
    expect(q("video-compare")!.getAttribute("aria-checked")).toBe("false");
    event({ event: "compare", on: true });
    expect(q("video-compare-line")!.textContent).toBe("ElőtteUtána");
    expect(q("video-compare")!.getAttribute("aria-checked")).toBe("true");
    expect(sent.some((m) => m.type === "video_event" && m.event === "compare")).toBe(false);
    click("btn-video-picture");
    expect(compares().at(-1)).toEqual({ op: "compare", on: false });
    expect(sent.at(-1)).toEqual({ type: "media", action: "play" });
    expect(q("video-compare-line")).toBeNull();
  });

  it("húzható egérrel és nyíllal, a lap közben nyitva marad", () => {
    fine(PAUSED);
    click("video-compare");
    event({ event: "compare", on: true });
    const line = q("video-compare-line")!;
    const p = (type: string, x: number, buttons: number) => act(() => void line.dispatchEvent(new MouseEvent(type, { bubbles: true, clientX: x, buttons })));
    expect(q("video-step")).toBeNull();   // a két kép egy kockáé: közben nem léptethető
    p("pointerdown", 420, 1);
    expect(q("video-panel-fine")).not.toBeNull();
    p("pointermove", 500, 1);
    expect(compares().at(-1)).toEqual({ op: "compare", on: true, x: 0.5 });
    p("pointermove", 700, 0);
    expect(useVideoStore.getState().compare!.x).toBe(0.5);
    p("pointermove", 2000, 1);
    expect(useVideoStore.getState().compare!.x).toBe(1);
    key("Home", line);
    expect(line.getAttribute("aria-valuenow")).toBe("0");
    expect(sent.some((m) => m.type === "media")).toBe(false);   // a billentyű nem teker
    click("video-compare");
    expect(q("video-step")).not.toBeNull();
    expect(sent.some((m) => m.type === "media")).toBe(false);   // eleve állt: nem indítja el
  });

  it("ha a film máshonnan elindul, a vonal eltűnik; ha az ablak nem tudja, a film folytatódik", () => {
    fine(PAUSED);
    click("video-compare");
    event({ event: "compare", on: true });
    state(PIC);
    expect(q("video-compare-line")).toBeNull();
    expect(compares().at(-1)).toEqual({ op: "compare", on: false });
    click("video-compare");
    state(PAUSED);
    event({ event: "compare", on: false });
    expect(useVideoStore.getState().compare).toBeNull();
    expect(sent.at(-1)).toEqual({ type: "media", action: "play" });
  });

  it("ha várakozás közben a film újratölt, a vonal eltűnik, és a film folytatódik; a végén és hibánál csak eltűnik", () => {
    fine();
    click("video-compare");
    state({ ...PIC, status: "opening", playing: false });
    expect(useVideoStore.getState().compare).toBeNull();
    expect(sent.filter((m) => m.type === "media").map((m) => m.action)).toEqual(["pause", "play"]);   // nem marad állva
    state(PIC);   // a lap a film visszatértével újra nyitva van
    click("video-compare");
    state(PAUSED);
    event({ event: "compare", on: true });
    const before = sent.length;
    state({ ...PIC, status: "ended", playing: false });
    expect(useVideoStore.getState().compare).toBeNull();
    expect(compares().at(-1)).toEqual({ op: "compare", on: false });
    expect(sent.slice(before).some((m) => m.type === "media")).toBe(false);
  });

  it("az E billentyű a lapot is nyitja, és újra megnyomva lekapcsol; másik kijelzőn nincs vonal", () => {
    start(PAUSED);
    key("e");
    expect(q("video-panel-fine")).not.toBeNull();
    expect(compares()).toEqual([{ op: "compare", on: true, x: 0.4 }]);
    key("e");
    expect(useVideoStore.getState().compare).toBeNull();
    event({ event: "screen", id: "1:TV", name: "Tévé", live: false });
    expect(q("video-compare")).toBeNull();
    key("e");
    expect(useVideoStore.getState().compare).toBeNull();
  });
});
