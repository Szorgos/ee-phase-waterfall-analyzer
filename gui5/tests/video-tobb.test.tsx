// @vitest-environment jsdom
// A videó 2. köre: Több és Fejezetek lap, idővonal (rajz: _eszkozok/rajzok-2026-12-29-video2/4-lejatszas.png; mezők:
// video-2-kor-mezok-2026-12-29.md). A motor válaszai itt kitaláltak, a mezőlista szerintiek; valódi motorral még nem futott.
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useKeysStore } from "@/store/keysStore";
import { usePlayerStore } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";
import { bindNativeVideo, previewKey, useVideoStore } from "@/store/videoStore";
import { buildNowPlayingViewSlots } from "@/views/NowPlayingView";
import { VideoTimeline } from "@/views/nowplaying/VideoTimeline";
import { useSettingsTabRequest } from "@/views/settings/settingsTabRequest";
import type { ServerMessage, VideoStateMessage } from "@/ws/protocol";
import * as session from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;
const q = <E extends HTMLElement = HTMLElement>(id: string) => document.querySelector<E>(`[data-testid="${id}"]`);
const click = (id: string) => act(() => q(id)!.click());
const key = (k: string, target: EventTarget = window) => act(() => void target.dispatchEvent(new KeyboardEvent("keydown", { key: k, bubbles: true, cancelable: true })));
let sent: Array<Record<string, unknown>>, native: Array<Record<string, unknown>>;
let host: HTMLDivElement, root: Root, unbind: () => void;
const DUR = 6000;
const ingest = (m: Record<string, unknown>) => act(() => useVideoStore.getState().ingestServerMessage(m as unknown as ServerMessage));
const state = (extra: Partial<VideoStateMessage> = {}) =>
  ingest({ type: "video_state", host: true, ready: true, token: 7, id: "v1", status: "playing", playing: true, title: "Hajnali kompok", duration: DUR, tracks: [], settings: {}, ...extra });
const caps = (...c: string[]) => act(() => useDspStore.setState({ caps: c }));
const start = (extra: Partial<VideoStateMessage> = {}) => {
  ingest({ type: "video_open", token: 7, path: "/x.mkv" });
  state(extra);
};
const status = (s: Record<string, unknown>) => act(() => useSystemStore.setState({ lastStatus: { type: "status", ...s } as never }));
const at = (position: number) => act(() => usePlayerStore.setState({ media: { ...usePlayerStore.getState().media, available: true, playing: false, position, duration: DUR, can: { ...usePlayerStore.getState().media.can, seek: true } } }));
const marks = (...items: Array<[number, number, string]>) => ingest({ type: "marks", id: "v1", items: items.map(([n, t, title]) => ({ n, t, title })) });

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
  window.aqVideoNative = vi.fn(async (r: Record<string, unknown>) => void native.push(r));
  window.aetherWindowFullscreen = vi.fn();
  vi.spyOn(HTMLElement.prototype, "getBoundingClientRect").mockReturnValue({ left: 100, top: 60, width: 1213, height: 20, right: 1313, bottom: 80, x: 100, y: 60, toJSON: () => "" } as DOMRect);
  useAppStore.setState({ lang: "hu", activeView: "cover", connectionPhase: "connected" });
  useDspStore.setState({ caps: [] });
  useSystemStore.setState({ lastStatus: null as never });
  useVideoStore.getState().onDisconnected();
  useVideoStore.setState({ engine: null, hereToken: 0, stoppedToken: 0, fullscreen: false, compare: null, marks: null, toast: null, previews: {}, screens: [], screen: { id: "", name: "", live: false }, askScreen: null });
  unbind = bindNativeVideo();
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
  act(() => root.render(<>{buildNowPlayingViewSlots().stage}<VideoTimeline duration={DUR}><input type="range" /></VideoTimeline></>));
});
afterEach(() => {
  act(() => root.unmount());
  unbind();
  host.remove();
  delete window.aqVideoNative;
  vi.useRealTimers();
  vi.restoreAllMocks();
});

describe("Kisablak", () => {
  const MINI = { features: ["mini"], mini: true };
  const asked = () => native.filter((n) => n.op === "mini");
  const event = (ev: Record<string, unknown>) => act(() => window.aqVideoEvent!(ev));

  it("a kép helyén a kártya áll, a gombja visszahozza a filmet; képesség nélkül semmi nem változik", () => {
    start({ mini: true });
    expect(q("video-mini-card")).toBeNull();
    expect(q("video-surface")).not.toBeNull();
    expect(asked()).toEqual([]);
    state(MINI);
    expect(q("video-surface")).toBeNull();
    expect(asked()[0]).toEqual({ op: "mini", muted: false, labels: { sound: "Hang", play: "Lejátszás", pause: "Szünet", back: "Vissza" } });
    expect(native).toContainEqual({ op: "rect", x: 0, y: 0, w: 0, h: 0, shown: false });
    expect(q("video-mini-card")!.textContent).toBe("A film a kisablakban megyVissza ide");
    event({ event: "poster", id: "v1", src: "data:image/jpeg;base64,AA" });
    expect(q("video-mini-card")!.querySelector("img")!.getAttribute("src")).toBe("data:image/jpeg;base64,AA");
    sent.length = 0;
    click("btn-video-mini-back");
    expect(sent).toEqual([{ type: "video_set", key: "mini", value: false }]);
    expect(q("video-mini-card")).not.toBeNull();   // a tényleges állás számít, nem a kérés
    state({ ...MINI, mini: false });
    expect(q("video-mini-card")).toBeNull();
    expect(q("video-surface")).not.toBeNull();
  });

  it("a K a kisablakot ki- és bekapcsolja; képesség nélkül és szövegmezőben nem csinál semmit", () => {
    start();
    sent.length = 0;
    key("k");
    expect(sent).toEqual([]);
    state({ features: ["mini"] });
    const field = document.createElement("input");
    host.append(field);
    key("k", field);
    field.remove();
    expect(sent).toEqual([]);
    key("k");
    expect(sent).toEqual([{ type: "video_set", key: "mini", value: true }]);
    state(MINI);
    key("k");
    expect(sent.at(-1)).toEqual({ type: "video_set", key: "mini", value: false });
    state({ features: ["mini"] });
    click("btn-video-more");
    expect(q("btn-video-mini")!.querySelector("kbd")!.textContent).toBe("K");
  });

  it("ha nem maradhat felül, kiírja; a teljes képernyő közben nem nyílik, és nyitva bezárul", () => {
    start({ features: ["mini"] });
    key("f");
    expect(useVideoStore.getState().fullscreen).toBe(true);
    state({ ...MINI, miniTop: false });
    expect(useVideoStore.getState().fullscreen).toBe(false);
    expect(q("video-mini-notop")!.textContent).toBe("Ezen az asztalon a kisablak nem maradhat a többi ablak fölött.");
    key("f");
    expect(useVideoStore.getState().fullscreen).toBe(false);
    key("e");
    expect(useVideoStore.getState().compare).toBeNull();
  });

  it("a némítás, a téma és a nyelv változása eljut az ablakhoz, változatlan állapot nem", async () => {
    const css = document.createElement("style");
    css.textContent = ':root[data-theme="studio-dark"]{--prog-fill:#fbbf24;--grad-on-ink:#1f1206} :root[data-theme="studio-light"]{--prog-fill:#9a4408;--grad-on-ink:#1f1206}';
    document.head.appendChild(css);
    const theme = async (v: string) => { document.documentElement.setAttribute("data-theme", v); await act(async () => { await Promise.resolve(); }); };
    try {
      start(MINI);
      state(MINI);
      expect(asked().length).toBe(1);
      await theme("studio-dark");
      expect(asked().at(-1)).toMatchObject({ accent: "#FBBF24", accentInk: "#1F1206" });
      await theme("studio-light");
      expect(asked().at(-1)).toMatchObject({ accent: "#9A4408", accentInk: "#FFFFFF" });
      act(() => usePlayerStore.setState({ volumeMuted: true }));
      expect(asked().at(-1)).toMatchObject({ muted: true });
      act(() => useAppStore.setState({ lang: "en" }));
      expect(asked().at(-1)).toMatchObject({ muted: true, labels: { sound: "Sound", play: "Play", pause: "Pause", back: "Back" } });
      expect(asked().length).toBe(5);
    } finally {
      css.remove();
      document.documentElement.removeAttribute("data-theme");
      usePlayerStore.setState({ volumeMuted: false });
    }
  });

  it("a kisablak gombjai a lejátszó útján mennek, a motornak külön esemény nem; a mini állása igen", () => {
    const toggleMute = vi.fn(), togglePlay = vi.fn(), was = usePlayerStore.getState();
    start(MINI);
    act(() => usePlayerStore.setState({ toggleMute, togglePlay, volumeAvailable: true }));
    sent.length = 0;
    event({ event: "mini_button", token: 7, button: "sound" });
    event({ event: "mini_button", token: 7, button: "play" });
    expect([toggleMute.mock.calls.length, togglePlay.mock.calls.length]).toEqual([1, 1]);
    expect(sent).toEqual([]);
    event({ event: "mini", token: 7, on: true, top: true });
    expect(sent).toEqual([{ type: "video_event", event: "mini", token: 7, on: true, top: true }]);
    act(() => usePlayerStore.setState({ toggleMute: was.toggleMute, togglePlay: was.togglePlay, volumeAvailable: was.volumeAvailable }));
  });
});

describe("Több lap, 2. kör", () => {
  it("régi motorral csak a pillanatkép, a Részletek és a Billentyűk van; J és R nem csinál semmit", () => {
    start();
    click("btn-video-more");
    expect([...q("video-panel-more")!.querySelectorAll<HTMLElement>("[data-testid]")].map((e) => e.dataset.testid)).toEqual(["btn-video-snapshot", "btn-video-details", "btn-video-keys"]);
    click("btn-video-more");
    key("j");
    key("r");
    expect(sent).toEqual([]);
    expect(q<HTMLButtonElement>("btn-video-chapters")!.disabled).toBe(true);
  });

  it("a Billentyűk sor a Beállítások lapjára visz; a kisablak helye megvan, de csak a mini képességgel látszik", () => {
    start({ features: ["mini"] });
    click("btn-video-more");
    click("btn-video-mini");
    expect(sent).toEqual([{ type: "video_set", key: "mini", value: true }]);
    click("btn-video-more");
    click("btn-video-keys");
    expect(useAppStore.getState().activeView).toBe("settings");
    expect(useSettingsTabRequest.getState().tab).toBe("keys");
  });

  it("elalvásidőzítő és megállás a film végén: a motor állapota látszik; egy perccel előtte szól, és kitolható", () => {
    caps("stop_after");
    start();
    click("btn-video-more");
    const sel = q<HTMLSelectElement>("video-sleep")!;
    expect([...sel.options].map((o) => o.textContent)).toEqual(["Ki", "15 perc", "30 perc", "45 perc", "60 perc", "90 perc"]);
    act(() => { sel.value = "45"; sel.dispatchEvent(new Event("change", { bubbles: true })); });
    expect(sent).toEqual([{ type: "stop_after", mode: "time", minutes: 45 }]);
    expect(sel.value).toBe("off");
    status({ stopAfter: { mode: "time", left: 2650 } });
    expect(sel.selectedOptions[0]!.textContent).toBe("még 45 perc");
    expect(q("video-sleep-soon")).toBeNull();
    status({ stopAfter: { mode: "time", left: 58 } });
    expect(q("video-sleep-soon")!.textContent).toContain("1 perc múlva megáll");
    click("btn-video-sleep-more");
    expect(sent.at(-1)).toEqual({ type: "stop_after", mode: "time", minutes: 16 });
    act(() => { sel.value = "off"; sel.dispatchEvent(new Event("change", { bubbles: true })); });
    expect(sent.at(-1)).toEqual({ type: "stop_after", mode: "off" });
    status({ stopAfter: { mode: "off" } });
    click("video-stop-end");
    expect(sent.at(-1)).toEqual({ type: "stop_after", mode: "item" });
    status({ stopAfter: { mode: "item" } });
    expect(q("video-stop-end")!.getAttribute("aria-checked")).toBe("true");
    click("video-stop-end");
    expect(sent.at(-1)).toEqual({ type: "stop_after", mode: "off" });
  });
});

describe("Részlet ismétlése", () => {
  it("R: kezdet, vég, befejezés; a kezdet elé tekerve új kezdet lesz", () => {
    caps("loop");
    start({ features: ["loop"] });
    at(2650);
    key("r");
    expect(sent.at(-1)).toEqual({ type: "loop_set", a: 2650 });
    status({ loop: { a: 2650 } });
    expect(q("video-loop-note")!.textContent).toBe("Ismétlés innen: 44:10EddigBefejezés");
    expect([q("video-loop-a") !== null, q("video-loop-b")]).toEqual([true, null]);
    at(2000);
    key("r");
    expect(sent.at(-1)).toEqual({ type: "loop_set", a: 2000 });
    at(3370);
    click("btn-video-loop-end");
    expect(sent.at(-1)).toEqual({ type: "loop_set", a: 2650, b: 3370 });
    status({ loop: { a: 2650, b: 3370 } });
    expect(q("video-loop-note")!.textContent).toBe("Ismétlés: 44:10 – 56:10Befejezés");
    key("r");
    expect(sent.at(-1)).toEqual({ type: "loop_set", a: -1 });
    status({});
    expect(q("video-loop-note")).toBeNull();
    expect(q("video-loop-a")).toBeNull();
  });

  it("filmnél csak akkor van, ha az ablak is tudja; a motor képessége egymaga a zenéé", () => {
    caps("loop");
    start();
    status({ loop: { a: 1000, b: 2000 } });
    click("btn-video-more");
    expect(q("btn-video-loop")).toBeNull();
    click("btn-video-more");
    key("r");
    expect(sent).toEqual([]);
    for (const id of ["video-loop-a", "video-loop-note"]) expect(q(id), id).toBeNull();
    state({ features: ["loop"] });
    for (const id of ["video-loop-a", "video-loop-note"]) expect(q(id), id).not.toBeNull();
    click("btn-video-more");
    expect(q("btn-video-loop")).not.toBeNull();
  });

  it("a fogantyúk húzhatók; elengedéskor megy ki, és nem léphetik át egymást", () => {
    caps("loop");
    start({ features: ["loop"] });
    status({ loop: { a: 1000, b: 2000 } });
    const move = (id: string, xs: number[]) => {
      const el = q(id)!, p = (type: string, x: number) => act(() => void el.dispatchEvent(new MouseEvent(type, { bubbles: true, clientX: x, buttons: 1 })));
      p("pointerdown", 0);
      xs.forEach((x) => p("pointermove", x));
      const before = sent.length;
      p("pointerup", xs.at(-1)!);
      return sent.slice(before);
    };
    // 1200 képpont = 6000 mp, a sáv 106,5-nél kezdődik
    expect(move("video-loop-b", [606.5, 706.5])).toEqual([{ type: "loop_set", a: 1000, b: 3000 }]);
    expect(move("video-loop-a", [1200])).toEqual([{ type: "loop_set", a: 1999, b: 2000 }]);
    expect(move("video-loop-b", [106.5])).toEqual([{ type: "loop_set", a: 1000, b: 1001 }]);
    expect(sent.length).toBe(3);
    key("ArrowRight", q("video-loop-a")!);
    expect(sent.at(-1)).toEqual({ type: "loop_set", a: 1001, b: 2000 });
    expect(q("video-loop-a")!.getAttribute("aria-valuetext")).toBe("16:40");
  });
});

describe("Saját jelölések", () => {
  it("megnyitáskor kéri a film jelöléseit, egyszer; a másik filmé nem marad ott; hálózati filmnél nincs", () => {
    caps("marks");
    start();
    state();
    expect(sent).toEqual([{ type: "marks_get", id: "v1" }]);
    marks([2, 3873, "Kikötés"], [1, 2958, ""]);
    expect(useVideoStore.getState().marks!.items.map((m) => m.n)).toEqual([1, 2]);
    ingest({ type: "marks", id: "masik", items: [] });
    expect(useVideoStore.getState().marks!.items.length).toBe(2);
    expect(document.querySelectorAll('[data-testid="video-mark-sign"]').length).toBe(2);
    state({ token: 8, id: "v2" });
    expect(useVideoStore.getState().marks).toBeNull();
    expect(sent.at(-1)).toEqual({ type: "marks_get", id: "v2" });
    sent.length = 0;
    ingest({ type: "video_open", token: 9, path: "" });
    state({ token: 9, id: undefined });
    expect(sent).toEqual([]);
    expect(q<HTMLButtonElement>("btn-video-chapters")!.disabled).toBe(true);
  });

  it("J jelöl, és csak a saját kérés után van visszajelzés", () => {
    caps("marks");
    start();
    marks([1, 100, "régi"]);
    expect(q("video-toast")).toBeNull();
    at(2958.04);
    key("j");
    expect(sent.at(-1)).toEqual({ type: "mark_add", id: "v1", t: 2958, title: "" });
    marks([1, 100, "régi"], [2, 2958, ""]);
    expect(q("video-toast")!.textContent).toBe("Jelölés hozzáadva");
    act(() => void vi.advanceTimersByTime(6100));
    marks([1, 100, "régi"], [2, 2958, ""], [3, 5000, "másik ablakból"]);
    expect(q("video-toast")).toBeNull();
  });

  it("a Fejezetek lap két füle: a jelölések listája képpel, ugrás, átnevezés, törlés", () => {
    caps("marks");
    start({ chapters: [{ t: 0, title: "A móló" }, { t: 842, title: "Hajnali indulás" }] });
    click("btn-video-chapters");
    expect(q("video-chapter-1")).not.toBeNull();
    click("video-chapter-tab-marks");
    expect(q("video-no-marks")).not.toBeNull();
    marks([4, 2958, "Az első komp"], [7, 3873, ""]);
    expect(q("video-chapter-tab-marks")!.textContent).toBe("Jelöléseim · 2");
    expect(q("video-mark-4")!.textContent).toBe("Az első komp49:18");
    expect(q("video-mark-7")!.textContent).toBe("2. jelölés1:04:33");
    const pk = previewKey(2958, DUR);
    expect(native.filter((n) => n.op === "preview").map((n) => n.t)).toContain(Number(pk));
    act(() => window.aqVideoEvent!({ event: "preview", token: 7, t: Number(pk), src: "data:image/jpeg;base64,AA" }));
    expect(q("video-mark-4")!.querySelector("img")).not.toBeNull();
    const seek = vi.fn();
    act(() => usePlayerStore.setState({ seekTo: seek as never }));
    click("btn-video-mark-7");
    expect(seek).toHaveBeenCalledWith(3873);
    click("btn-video-mark-rename-7");
    const input = q<HTMLInputElement>("video-mark-name-7")!;
    act(() => {
      Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(input, "  Kikötés ");
      input.dispatchEvent(new Event("input", { bubbles: true }));
    });
    key("Enter", input);
    expect(sent.at(-1)).toEqual({ type: "mark_rename", id: "v1", n: 7, title: "Kikötés" });
    expect(sent.filter((m) => m.type === "mark_rename").length).toBe(1);
    click("btn-video-mark-rename-4");
    key("Escape", q("video-mark-name-4")!);
    expect(q("video-mark-name-4")).toBeNull();
    expect(q("video-panel-chapters")).not.toBeNull();
    click("btn-video-mark-remove-4");
    expect(sent.at(-1)).toEqual({ type: "mark_remove", id: "v1", n: 4 });
  });
});
