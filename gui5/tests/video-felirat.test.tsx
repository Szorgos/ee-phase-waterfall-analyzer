// @vitest-environment jsdom
// A videó 2. köre: Felirat lap és külön hangfájl (rajz: _eszkozok/rajzok-2026-12-29-video2/3-felirat.png, 6-hang.png; mezők:
// video-2-kor-mezok-2026-12-29.md). A motor és az ablak válaszai kitaláltak, valódi motorral még nem futott.
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { useAppStore } from "@/store/appStore";
import { useKeysStore } from "@/store/keysStore";
import { usePlayerStore } from "@/store/playerStore";
import { bindNativeVideo, MAX_TEXT_LINES, TEXT_STALL_MS, useVideoStore } from "@/store/videoStore";
import { buildNowPlayingViewSlots } from "@/views/NowPlayingView";
import type { ServerMessage, VideoStateMessage } from "@/ws/protocol";
import * as session from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;
const q = <E extends HTMLElement = HTMLElement>(id: string) => document.querySelector<E>(`[data-testid="${id}"]`);
const click = (id: string) => act(() => q(id)!.click());
const key = (k: string) => act(() => void window.dispatchEvent(new KeyboardEvent("keydown", { key: k, bubbles: true, cancelable: true })));
const choose = (id: string, v: string) => act(() => { const s = q<HTMLSelectElement>(id)!; s.value = v; s.dispatchEvent(new Event("change", { bubbles: true })); });
let sent: Array<Record<string, unknown>>, native: Array<Record<string, unknown>>;
let host: HTMLDivElement, root: Root, unbind: () => void;
const TRACKS = [
  { id: 3, kind: "sub" as const, lang: "hun", codec: "subrip" },
  { id: 4, kind: "sub" as const, lang: "eng", codec: "subrip" },
  { id: 5, kind: "sub" as const, lang: "ger", codec: "hdmv_pgs_subtitle" },
  { id: 6, kind: "sub" as const, lang: "fra", codec: "ass" },
];
const PREFS = { subStyle: "box", subFont: "sans", subColor: "#FFFFFF", subOutline: "none", subBox: "solid", night: false };
const ingest = (m: Record<string, unknown>) => act(() => useVideoStore.getState().ingestServerMessage(m as unknown as ServerMessage));
const state = (extra: Partial<VideoStateMessage> = {}) =>
  ingest({ type: "video_state", host: true, ready: true, token: 7, status: "playing", playing: true, title: "Hajnali kompok", duration: 1000, tracks: TRACKS, sid: 3, settings: {}, ...extra });
const SUB = { features: ["substyle", "sub2", "substext"], prefs: PREFS };
const start = (extra: Partial<VideoStateMessage> = {}) => {
  ingest({ type: "video_open", token: 7, path: "/x.mkv" });
  state(extra);
  sent.length = 0;
  native.length = 0;
};
const event = (ev: Record<string, unknown>) => act(() => window.aqVideoEvent!(ev));
const last = () => sent.at(-1);

beforeAll(() => {
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(fs.readFileSync(path.resolve(__dirname, "../../gui_i18n.js"), "utf8"), sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as typeof window.AQ_I18N;
});
beforeEach(() => {
  localStorage.clear();
  useKeysStore.getState().resetAll();
  sent = [];
  native = [];
  vi.spyOn(session, "sendEngineMessage").mockImplementation((m) => {
    if (m.type !== "video_list") sent.push(m as unknown as Record<string, unknown>);
    return true;
  });
  window.aqVideoNative = vi.fn(async (r: Record<string, unknown>) => void native.push(r));
  useAppStore.setState({ lang: "hu", activeView: "cover", connectionPhase: "connected" });
  useVideoStore.setState({ engine: null, hereToken: 0, subtitle: "", subtitle2: "", text: null, fullscreen: false, toast: null, screens: [], screen: { id: "", name: "", live: false }, askScreen: null, lines: null });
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
  vi.restoreAllMocks();
});

describe("Felirat lap, 2. kör", () => {
  it("régi motorral a lap a mai, a felirat stílusa sem változik; D és T nem csinál semmit", () => {
    start();
    event({ event: "subtitle", token: 7, text: "Az első komp" });
    expect(q("video-subtitle")!.hasAttribute("data-back")).toBe(false);
    click("btn-video-subs");
    for (const id of ["video-sub2", "video-sub-style-box", "btn-video-read", "btn-video-subs-more"]) expect(q(id), id).toBeNull();
    for (const id of ["video-subsize-m", "video-subpos-top", "video-subdelay-plus", "btn-video-align"]) expect(q(id), id).not.toBeNull();
    click("btn-video-subs");
    key("d");
    key("t");
    expect([sent, native.filter((n) => n.op === "lines")]).toEqual([[], []]);
  });

  it("kész stílusok és a Saját: a prefs szerint látszik, a filmen is; az alaphelyzet csak az eltérőt küldi", () => {
    start(SUB);
    event({ event: "subtitle", token: 7, text: "Az első komp" });
    expect(q("video-subtitle")!.dataset.back).toBe("box");
    click("btn-video-subs");
    click("video-sub-style-yellow");
    expect(last()).toEqual({ type: "video_set", key: "subStyle", value: "yellow" });
    expect(q("video-sub-style-box")!.getAttribute("aria-checked")).toBe("true");
    state({ ...SUB, prefs: { ...PREFS, subStyle: "yellow" } });
    expect([q("video-subtitle")!.dataset.back, q("video-subtitle")!.style.getPropertyValue("--sub-color")]).toEqual(["none", "#FFC44D"]);
    click("video-sub-style-custom");
    expect(last()).toEqual({ type: "video_set", key: "subStyle", value: "custom" });
    state({ ...SUB, prefs: { ...PREFS, subStyle: "custom", subFont: "serif", subColor: "#f0d3ae", subOutline: "thick", subBox: "none" } });
    expect(q("video-panel-style")).not.toBeNull();
    expect({ ...q("video-subtitle")!.dataset }).toMatchObject({ font: "serif", edge: "thick", back: "none" });
    expect(q("video-sub-color-cream")!.getAttribute("aria-checked")).toBe("true");
    click("video-sub-color-blue");
    click("video-sub-font-mono");
    click("video-sub-edge-thin");
    click("video-sub-back-half");
    expect(sent.slice(-4).map((m) => [m.key, m.value])).toEqual([["subColor", "#7CB0FF"], ["subFont", "mono"], ["subOutline", "thin"], ["subBox", "half"]]);
    sent.length = 0;
    click("btn-video-style-reset");
    expect(sent.map((m) => [m.key, m.value])).toEqual([["subFont", "sans"], ["subColor", "#FFFFFF"], ["subOutline", "none"], ["subBox", "solid"]]);
    click("btn-video-back");
    expect(q("video-panel-subs")).not.toBeNull();
    click("btn-video-subs-more");
    expect(q("video-subpos-top")).not.toBeNull();
  });

  it("második felirat: képes és az első nem választható; a D az utoljára használtat kapcsolja vissza", () => {
    start(SUB);
    click("btn-video-subs");
    expect([...q<HTMLSelectElement>("video-sub2")!.options].map((o) => o.textContent)).toEqual(["Ki", "Angol", "Francia"]);
    choose("video-sub2", "6");
    expect(last()).toEqual({ type: "video_set", key: "sid2", value: 6 });
    state({ ...SUB, settings: { sid2: 6 } });
    expect(q("video-sub2-top")).toBeNull();
    click("btn-video-subs");
    key("d");
    expect(last()).toEqual({ type: "video_set", key: "sid2", value: -1 });
    state(SUB);
    key("d");
    expect(last()).toEqual({ type: "video_set", key: "sid2", value: 6 });
    event({ event: "subtitle", token: 7, text: "Az első komp", text2: "The first ferry" });
    expect(q("video-subtitle")!.textContent).toBe("Az első kompThe first ferry");
    expect(q("video-subtitle")!.dataset.top).toBe("false");
    // formázott első: azt az ablak rajzolja, a második felülre kerül, és ezt a lap megmondja
    state({ ...SUB, sid: 6, settings: { sid2: 4 } });
    event({ event: "subtitle", token: 7, text: "", text2: "The first ferry" });
    expect(q("video-subtitle")!.dataset.top).toBe("true");
    click("btn-video-subs");
    expect(q("video-sub2-top")!.textContent).toBe("A második felirat felül látszik, mert az első formázott.");
    state({ ...SUB, sid: -1 });
    expect(q<HTMLSelectElement>("video-sub2")!.disabled).toBe(true);
  });

  it("felirat olvasása: darabonként töltődik, kereshető, kattintásra a késéssel együtt odaugrik", () => {
    const seek = vi.fn();
    act(() => usePlayerStore.setState({ seekTo: seek, media: { ...usePlayerStore.getState().media, available: true, playing: false, position: 106, duration: 1000 } }));
    start({ ...SUB, settings: { subDelayMs: 2000 } });
    key("t");
    expect(native).toContainEqual({ op: "lines", all: true });
    expect(q("video-read-state")!.textContent).toBe("Beolvasva: 0%");
    event({ event: "lines", token: 7, from: 100, to: 200, lines: [{ t: 104, text: "Az első komp", text2: "The first ferry" }, { t: 150, text: "Azóta más áll" }], done: false });
    expect(q("video-read-state")!.textContent).toBe("Beolvasva: 10%");
    event({ event: "lines", token: 7, from: 0, to: 100, lines: [{ t: 20, text: "Minden reggel?" }, { t: 104, text: "Az első komp", text2: "The first ferry" }], done: false });
    const rows = () => [...q("video-read-lines")!.children].map((r) => r.textContent);
    expect(rows()).toEqual(["0:20Minden reggel?", "1:44Az első kompThe first ferry", "2:30Azóta más áll"]);
    expect(q("video-read-lines")!.children[1]!.getAttribute("aria-current")).toBe("true");
    act(() => (q("video-read-lines")!.children[2] as HTMLElement).click());
    expect(seek).toHaveBeenCalledWith(152);
    act(() => {
      const el = q<HTMLInputElement>("video-read-search")!;
      Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, "FERRY");
      el.dispatchEvent(new Event("input", { bubbles: true }));
    });
    expect(rows()).toEqual(["1:44Az első kompThe first ferry"]);
    expect(q("video-read-state")!.textContent).toBe("1 találat · Beolvasva: 20%");
    event({ event: "lines", token: 7, from: 900, to: 950, lines: [], done: false });   // a köztes rész még hiányzik
    expect(q("video-read-state")!.textContent).toBe("1 találat · Beolvasva: 25%");
    event({ event: "lines", token: 7, from: 200, to: 1000, lines: [], done: true });
    expect(q("video-read-state")!.textContent).toBe("1 találat");
    click("video-read-clear");   // a × a teljes listát adja vissza, és a mezőben marad a kurzor
    expect(rows()).toHaveLength(3);
    expect(q("video-read-clear")).toBeNull();
    expect(document.activeElement).toBe(q("video-read-search"));
    expect(q("video-read-state")!.textContent).toBe("Kattints egy sorra, és a film odaugrik.");
    // újranyitva nem kéri még egyszer; másik sávnál igen, és a régi darab már nem kerül bele
    const asked = () => native.filter((n) => n.op === "lines" && n.all).length;
    key("t");
    key("t");
    expect(asked()).toBe(1);
    state({ ...SUB, sid: 5 });
    expect(asked()).toBe(2);
    event({ event: "lines", token: 7, from: 0, to: 0, lines: [], done: true, picture: true });
    expect(q("video-read-none")!.textContent).toBe("Ez képes felirat, nincs olvasható szövege.");
  });

  it("felirat olvasása: ami nem olvasható ki, arról mondat szól, nem üres lista", () => {
    start(SUB);
    key("t");
    event({ event: "lines", token: 7, from: 0, to: 0, lines: [], done: true, picture: false });
    expect(q("video-read-none")!.textContent).toBe("Ebből a filmből a teljes felirat nem olvasható ki. Hálózati filmnél ez mindig így van.");
    expect(q("video-read-lines")).toBeNull();
  });

  it("felirat olvasása: végigolvasott, de szöveg nélküli feliratnál nem ez a mondat jön", () => {
    start(SUB);
    key("t");
    event({ event: "lines", token: 7, from: 0, to: 1000, lines: [], done: true, picture: false });
    expect(q("video-read-none")).toBeNull();
  });

  it("felirat olvasása: ha megszakad, ezt írja ki; az Újra a sorokat megtartva újrakezdi", () => {
    vi.useFakeTimers();
    try {
      const asked = () => native.filter((n) => n.op === "lines" && n.all).length;
      const wait = (ms: number) => act(() => void vi.advanceTimersByTime(ms));
      start(SUB);
      key("t");
      wait(TEXT_STALL_MS - 1000);
      event({ event: "lines", token: 7, from: 0, to: 100, lines: [{ t: 20, text: "Minden reggel?" }], done: false });
      wait(TEXT_STALL_MS - 1000);
      expect(q("video-read-state")!.textContent).toBe("Beolvasva: 10%");
      expect(q("btn-video-read-again")).toBeNull();
      wait(1000);
      expect(q("video-read-state")!.textContent).toBe("Az olvasás megszakadt.");
      expect(q("video-read-lines")!.children.length).toBe(1);
      click("btn-video-read-again");
      expect(asked()).toBe(2);
      expect(q("video-read-state")!.textContent).toBe("Beolvasva: 0%");
      expect(q("video-read-lines")!.children.length).toBe(1);
      // egy megkésett darab a kiírást is eltünteti, a vége után pedig nincs több figyelés
      wait(TEXT_STALL_MS);
      expect(q("btn-video-read-again")).not.toBeNull();
      event({ event: "lines", token: 7, from: 0, to: 100, lines: [{ t: 20, text: "Minden reggel?" }], done: false });
      expect(q("btn-video-read-again")).toBeNull();
      expect(q("video-read-lines")!.children.length).toBe(1);
      event({ event: "lines", token: 7, from: 100, to: 1000, lines: [], done: true });
      wait(TEXT_STALL_MS * 2);
      expect(q("video-read-state")!.textContent).toBe("Kattints egy sorra, és a film odaugrik.");
      expect(q("btn-video-read-again")).toBeNull();
    } finally {
      vi.useRealTimers();
    }
  });

  it("felirat olvasása: 25 000 soros feliratnál a korlátnál megáll, a végére illő darabot nem másolja újra, a sorrend jó", () => {
    const chunk = (start: number, count: number) => Array.from({ length: count }, (_, i) => ({ t: (start + i) * 0.1, text: `Sor ${start + i}` }));
    const isOrdered = (list: ReadonlyArray<{ t: number }>) => list.every((l, i) => i === 0 || l.t >= list[i - 1]!.t);
    start(SUB);
    act(() => useVideoStore.getState().askText());
    event({ event: "lines", token: 7, from: 0, to: 1000, lines: chunk(0, 10_000), done: false });
    const refAfterFirst = useVideoStore.getState().text!.list;
    expect(refAfterFirst).toHaveLength(10_000);
    // Időben a végére illő darab: a lista referenciája marad (nincs teljes másolás/újrarendezés)
    event({ event: "lines", token: 7, from: 1000, to: 1800, lines: chunk(10_000, 8_000), done: false });
    expect(useVideoStore.getState().text!.list).toBe(refAfterFirst);
    expect(useVideoStore.getState().text!.list).toHaveLength(18_000);
    // A harmadik darab túllépné a 20 000-es korlátot (összesen 25 000 sor)
    event({ event: "lines", token: 7, from: 1800, to: 2500, lines: chunk(18_000, 7_000), done: false });
    const capped = useVideoStore.getState().text!;
    expect(capped.list).toHaveLength(MAX_TEXT_LINES);
    expect(capped.done).toBe(true);
    expect(capped.list[0]).toEqual({ t: 0, text: "Sor 0" });
    expect(capped.list[MAX_TEXT_LINES - 1]).toEqual({ t: (MAX_TEXT_LINES - 1) * 0.1, text: `Sor ${MAX_TEXT_LINES - 1}` });
    expect(isOrdered(capped.list)).toBe(true);

    // Kevert sorrendben (előbb a film vége, utána az eleje) is a korlátnál áll meg, jó időrendben
    state({ ...SUB, sid: 4 });
    act(() => useVideoStore.getState().askText());
    event({ event: "lines", token: 7, from: 1000, to: 2500, lines: chunk(10_000, 15_000), done: false });
    event({ event: "lines", token: 7, from: 0, to: 1000, lines: chunk(0, 10_000), done: false });
    const mixed = useVideoStore.getState().text!;
    expect(mixed.list).toHaveLength(MAX_TEXT_LINES);
    expect(mixed.done).toBe(true);
    expect(mixed.list[0]!.t).toBe(0);
    expect(isOrdered(mixed.list)).toBe(true);
  });

  it("az igazítás darabja és az olvasásé nem keveredik", () => {
    start(SUB);
    click("btn-video-subs");
    click("btn-video-align");
    event({ event: "lines", token: 7, from: 0, to: 1000, lines: [{ t: 5, text: "egy" }], done: false });
    expect(q("video-lines")).toBeNull();
    event({ event: "lines", token: 7, from: 0, to: 1000, lines: [{ t: 5, text: "egy" }] });
    expect(q("video-lines")!.children.length).toBe(1);
    expect(useVideoStore.getState().text).toBeNull();
  });
});

describe("Külön hangfájl a filmhez", () => {
  const F = { features: ["audiofile"], aid: 1, tracks: [{ id: 1, kind: "audio" as const, lang: "hun", channels: 6 }] };
  it("megnyitás, a kiválasztott neve, vissza a film hangjára; a film sávja is visszavált", () => {
    start(F);
    click("btn-video-audio");
    expect(q("btn-video-audiofile")!.textContent).toBe("Külön hangfájl a filmhez…");
    click("btn-video-audiofile");
    expect(native).toEqual([{ op: "audiofile" }]);
    state({ ...F, audioFile: { name: "Rendezői hang.flac" } });
    expect(q("video-audio-file")!.textContent).toContain("Rendezői hang.flac");
    expect(q("video-audio-1")!.getAttribute("aria-checked")).toBe("false");
    expect(q("video-speech")).toBeNull();
    expect(q("btn-video-audiofile")!.textContent).toBe("Másik hangfájl…");
    click("btn-video-audio-clear");
    expect(native.at(-1)).toEqual({ op: "audiofile", clear: true });
    click("video-audio-1");
    expect(native.at(-1)).toEqual({ op: "audiofile", clear: true });
    expect(last()).toEqual({ type: "video_set", key: "aid", value: 1 });
  });

  it("eltűnt és megnyithatatlan fájlnál kiírja, mi szól; régi ablaknál nincs gomb", () => {
    start(F);
    click("btn-video-audio");
    state({ ...F, audioFile: { name: "Rendezői hang.flac", missing: true } });
    expect(q("video-audio-missing")!.textContent).toBe("A külön hangfájl nem található, a film saját hangja szól.");
    expect(q("video-audio-1")!.getAttribute("aria-checked")).toBe("true");
    event({ event: "audiofile", ok: true });
    expect(q("video-toast")).toBeNull();
    event({ event: "audiofile", ok: false });
    expect(q("video-toast")!.textContent).toBe("Ezt a hangfájlt nem sikerült megnyitni.");
    expect(sent.some((m) => m.type === "video_event")).toBe(false);
    state({ ...F, features: [] });
    expect(q("btn-video-audiofile")).toBeNull();
  });
});
