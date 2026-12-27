// @vitest-environment jsdom
// Videó a Most szól nézetben: a gazda bejelentkezése, a motor üzeneteinek átadása a natív résznek és vissza, a kép helye,
// felirat, teljes képernyő (a tényleges állapot jelzésével), hibák. A natív részt utánzat helyettesíti.
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { QueuePanel } from "@/components/QueuePanel";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";
import { bindNativeVideo, codecName, useVideoStore, videoVisible } from "@/store/videoStore";
import { buildNowPlayingViewSlots } from "@/views/NowPlayingView";
import { VIDEO_IDLE_MS } from "@/views/nowplaying/VideoStage";
import type { ServerMessage, VideoStateMessage } from "@/ws/protocol";
import * as session from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const q = <E extends HTMLElement = HTMLElement>(id: string) => document.querySelector<E>(`[data-testid="${id}"]`);
const PATH = "/filmek/titkos mappa/Hajnali vonat.mkv";
let sent: Array<Record<string, unknown>>;
let native: Array<Record<string, unknown>>;
let host: HTMLDivElement;
let root: Root;
let unbind: () => void;

const ingest = (m: Record<string, unknown>) => act(() => useVideoStore.getState().ingestServerMessage(m as unknown as ServerMessage));
const state = (extra: Partial<VideoStateMessage> = {}) =>
  ingest({
    type: "video_state", host: true, ready: true, token: 7, status: "playing", title: "Hajnali vonat", playing: true, width: 1920, height: 1080,
    fps: 23.976, vcodec: "hevc", hwdec: "", sid: 0, fullscreen: false, screen: "",
    tracks: [
      { id: 1, kind: "audio", lang: "hun" },
      { id: 1, kind: "sub", lang: "hun" },
      { id: 2, kind: "sub", lang: "eng", title: "SDH" },
    ],
    ...extra,
  });
const nativeEvent = (ev: Record<string, unknown>) => act(() => window.aqVideoEvent!(ev));
const start = (extra: Partial<VideoStateMessage> = {}) => {
  ingest({ type: "video_open", token: 7, path: PATH, start: 0, paused: false, device: "aqulify_sink", aid: 0, sid: 0, screen: "" });
  state(extra);
};
const click = (id: string) => act(() => q(id)!.click());
const key = (k: string) => act(() => window.dispatchEvent(new KeyboardEvent("keydown", { key: k, bubbles: true, cancelable: true })));

beforeAll(() => {
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(fs.readFileSync(path.resolve(__dirname, "../../gui_i18n.js"), "utf8"), sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as typeof window.AQ_I18N;
});

beforeEach(() => {
  vi.useFakeTimers();
  sent = [];
  native = [];
  vi.spyOn(session, "sendEngineMessage").mockImplementation((m) => {
    sent.push(m as unknown as Record<string, unknown>);
    return true;
  });
  window.aqVideoNative = vi.fn(async (r: Record<string, unknown>) => {
    native.push(r);
    return r.op === "init" ? { ready: true, mpv: "", decoders: ["h264"], screens: [] } : null;
  });
  window.aetherWindowFullscreen = vi.fn();
  vi.spyOn(HTMLElement.prototype, "getBoundingClientRect").mockReturnValue({ left: 12, top: 60, width: 800, height: 450, right: 812, bottom: 510, x: 12, y: 60, toJSON: () => "" } as DOMRect);
  useAppStore.setState({ lang: "hu", activeView: "sound", connectionPhase: "connected" });
  useVideoStore.setState({ engine: null, hereToken: 0, subtitle: "", fullscreen: false, openError: "" });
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
  delete window.aetherPickVideoFile;
  vi.useRealTimers();
  vi.restoreAllMocks();
});

describe("videó a Most szól nézetben", () => {
  it("a natív ablak gazdaként jelentkezik; böngészőben nincs bejelentkezés", async () => {
    await act(async () => useVideoStore.getState().onConnected());
    expect(sent).toEqual([{ type: "video_host", ready: true, mpv: "", decoders: ["h264"], screens: [] }]);
    useVideoStore.setState({ hereToken: 7 });
    await act(async () => useVideoStore.getState().onConnected());
    expect(sent[1]).toMatchObject({ type: "video_host", token: 7 });
    delete window.aqVideoNative;
    sent = [];
    await act(async () => useVideoStore.getState().onConnected());
    expect(sent).toEqual([]);
  });

  it("zenénél a borító marad; videónál a kép veszi át a helyét, és a natív rész megkapja, hova rajzoljon", () => {
    expect(q("cover-card")).not.toBeNull();
    start();
    expect(useAppStore.getState().activeView).toBe("cover");
    expect(q("cover-card")).toBeNull();
    expect(native.find((n) => n.op === "open")).toMatchObject({ token: 7, path: PATH });
    expect(native.filter((n) => n.op === "rect").at(-1)).toMatchObject({ x: 12, y: 60, w: 800, h: 450, shown: true });
    const html = document.documentElement;
    expect(html.getAttribute("data-video")).toBe("window");
    expect(html.style.getPropertyValue("--aq-hole")).toContain("path(evenodd");
    expect(q("video-specs")!.textContent).toBe("1920 × 1080 · H.265 · 23.98 kép/mp · Processzorral");
    state({ hwdec: "vaapi" });
    expect(q("video-specs")!.textContent).toContain("Videokártyával");
    state({ status: "idle", token: 0 });
    expect(q("cover-card")).not.toBeNull();
    expect(html.hasAttribute("data-video")).toBe(false);
    expect(html.style.getPropertyValue("--aq-hole")).toBe("");
    expect(native.at(-1)).toMatchObject({ op: "rect", shown: false });
  });

  it("az útvonal nem marad a tárolóban és a lapon", () => {
    start();
    expect(JSON.stringify(useVideoStore.getState())).not.toContain("titkos mappa");
    expect(document.body.innerHTML).not.toContain("titkos mappa");
  });

  it("a natív események a motorhoz mennek; a felirat és az ablakállapot a lapé", () => {
    start();
    sent = [];
    nativeEvent({ token: 7, event: "position", position: 12.5, playing: true });
    nativeEvent({ token: 7, event: "subtitle", text: "Tedd el a jegyet\na kabátzsebedbe" });
    expect(sent).toEqual([{ type: "video_event", token: 7, event: "position", position: 12.5, playing: true }]);
    expect(q("video-subtitle")!.textContent).toBe("Tedd el a jegyet\na kabátzsebedbe");
    nativeEvent({ token: 6, event: "subtitle", text: "régi film" });
    expect(q("video-subtitle")!.textContent).toContain("Tedd el");
    ingest({ type: "video_cmd", token: 7, action: "pause" });
    expect(native.at(-1)).toMatchObject({ op: "cmd", action: "pause" });
  });

  it("a felirat a gombok fölé csúszik, amíg azok látszanak", () => {
    start();
    nativeEvent({ token: 7, event: "subtitle", text: "Sor" });
    expect(q("video-subtitle")!.dataset.raised).toBe("true");
    act(() => vi.advanceTimersByTime(VIDEO_IDLE_MS + 10));
    expect(q("video-controls")!.dataset.hidden).toBe("true");
    expect(q("video-subtitle")!.dataset.raised).toBe("false");
    expect(native.filter((n) => n.op === "lift").at(-1)).toEqual({ op: "lift", on: false });
    state({ status: "paused", playing: false });
    expect(q("video-controls")!.dataset.hidden).toBe("false");
    expect(q("video-subtitle")!.dataset.raised).toBe("true");
  });

  it("feliratválasztó: a sávok neve, a választás a motorhoz megy, az állapot a motoré", () => {
    start();
    click("btn-video-subtitles");
    const rows = [...q("video-sub-menu")!.querySelectorAll("button")];
    expect(rows.map((r) => r.textContent)).toEqual(["Ki", "Magyar", "Angol (SDH)"]);
    sent = [];
    click("video-sub-2");
    expect(sent).toEqual([{ type: "video_set", key: "sid", value: 2 }]);
    expect(q("video-sub--1")!.getAttribute("aria-checked")).toBe("true");
    state({ sid: 2 });
    expect(q("video-sub-2")!.getAttribute("aria-checked")).toBe("true");
    key("Escape");
    expect(q("video-sub-menu")).toBeNull();
  });

  it("teljes képernyő: F-fel és távolról; a motor a tényleges ablakállapotot kapja", () => {
    start();
    sent = [];
    key("f");
    expect(q("video-fullscreen")).not.toBeNull();
    expect(document.documentElement.getAttribute("data-video")).toBe("full");
    expect(window.aetherWindowFullscreen).toHaveBeenCalledWith(true);
    const views = () => sent.filter((m) => m.event === "view").map((m) => m.fullscreen);
    expect(views()).toEqual([false]);   // az ablak még nem váltott
    nativeEvent({ event: "window", fullscreen: true });
    expect(views()).toEqual([false, true]);
    click("btn-video-fs-exit");
    nativeEvent({ event: "window", fullscreen: false });
    expect(q("video-fullscreen")).toBeNull();
    expect(views()).toEqual([false, true, false]);
    ingest({ type: "video_cmd", token: 7, action: "set", key: "fullscreen", value: true });
    expect(q("video-fullscreen")).not.toBeNull();
    expect(native.some((n) => n.key === "fullscreen")).toBe(false);
    state({ status: "idle", token: 0 });
    expect(q("video-fullscreen")).toBeNull();
  });

  it("teljes képernyőn az Esc előbb a feliratmenüt zárja be", () => {
    start();
    key("f");
    click("btn-video-subtitles");
    key("Escape");
    expect(q("video-sub-menu")).toBeNull();
    expect(q("video-fullscreen")).not.toBeNull();
    key("Escape");
    expect(q("video-fullscreen")).toBeNull();
  });

  it("hiba: megmondja, mi hiányzik, és továbbléphet a sorban", () => {
    act(() => usePlayerStore.setState({ queueIndex: 0, queueCount: 2 }));
    start({ status: "error", error: "no_decoder", codec: "hevc", playing: false });
    expect(q("video-message")!.textContent).toContain("Ehhez a filmhez hiányzik egy kodek a gépedről: H.265.");
    expect(document.documentElement.hasAttribute("data-video")).toBe(false);
    sent = [];
    click("btn-video-next");
    expect(sent).toContainEqual({ type: "queue_jump", index: 1 });
    expect(codecName("eac3")).toBe("E-AC-3");
  });

  it("a jelút film közben soha nem „Bitpontos”, érintetlen láncnál sem", () => {
    act(() => useSystemStore.setState({ lastStatus: { type: "status", path: { transparent: true } } as never }));
    expect(document.querySelector(".aq-np-dsp-card")!.textContent).toContain("Bitpontos");
    start({ acodec: "aac" });
    const text = document.querySelector(".aq-np-dsp-card")!.textContent!;
    expect(text).not.toContain("Bitpontos");
    expect(text).toContain("Videó · AAC");
  });

  it("másik ablakban menő film: nincs lyuk, csak a tájékoztatás", () => {
    state();
    expect(q("video-message")!.textContent).toContain("egy másik Aqulify-ablakban");
    expect(document.documentElement.hasAttribute("data-video")).toBe(false);
  });

  it("megszakadt film után a zene nézete tér vissza, ha zene szól", () => {
    const lost = { type: "video_state", status: "idle", error: "host_lost" } as VideoStateMessage;
    expect(videoVisible(lost, false)).toBe(true);
    expect(videoVisible(lost, true)).toBe(false);
    expect(videoVisible(null, false)).toBe(false);
  });

  it("Megnyitás: csak videót tudó ablakban; a kiválasztott fájl a sorba kerül, a hiba látszik", async () => {
    const other = document.createElement("div");
    document.body.appendChild(other);
    const r2 = createRoot(other);
    act(() => r2.render(<QueuePanel />));
    expect(q("btn-video-open")).toBeNull();
    window.aetherPickVideoFile = async () => PATH;
    state({ status: "idle", token: 0 });
    sent = [];
    await act(async () => q("btn-video-open")!.click());
    expect(sent).toContainEqual({ type: "queue_play", source: "files", paths: [PATH] });
    ingest({ type: "queue_result", ok: false, error: "not_video" });
    expect(q("video-open-error")!.textContent).toContain("nem videó");
    act(() => r2.unmount());
    other.remove();
  });
});
