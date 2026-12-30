// @vitest-environment jsdom
// Videó a Most szól nézetben: a gazda bejelentkezése, a motor üzeneteinek átadása a natív résznek és vissza, a kép helye,
// felirat, teljes képernyő (a tényleges állapot jelzésével), hibák. A natív részt utánzat helyettesíti.
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { PlayerBar } from "@/components/PlayerBar";
import { QueuePanel } from "@/components/QueuePanel";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";
import { bindNativeVideo, codecName, STORAGE_VIDEO_SCREEN, useVideoStore, videoVisible } from "@/store/videoStore";
import { buildNowPlayingViewSlots } from "@/views/NowPlayingView";
import { REACTION_S, RESUME_CARD_MS } from "@/views/nowplaying/VideoPanels";
import { FEDORA_COMMANDS } from "@/views/nowplaying/CodecGuide";
import { isVideoUrl } from "@/components/OpenMenu";
import { VideoDrop } from "@/views/nowplaying/VideoQueue";
import { ASK_IDLE_MS, ScreenChooser } from "@/views/nowplaying/VideoScreen";
import { VIDEO_IDLE_MS } from "@/views/nowplaying/VideoStage";
import { parseTime } from "@/views/nowplaying/VideoTimeline";
import type { ServerMessage, VideoStateMessage } from "@/ws/protocol";
import * as session from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const q = <E extends HTMLElement = HTMLElement>(id: string) => document.querySelector<E>(`[data-testid="${id}"]`);
const PATH = "/filmek/titkos mappa/Hajnali vonat.mkv";
let sent: Array<Record<string, unknown>>;
let listAsked = 0;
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
    if (m.type === "video_list") listAsked++;   // a háttérben, minden váltásnál
    else sent.push(m as unknown as Record<string, unknown>);
    return true;
  });
  window.aqVideoNative = vi.fn(async (r: Record<string, unknown>) => {
    native.push(r);
    return r.op === "init" ? { ready: true, mpv: "", decoders: ["h264"], screens: [] } : null;
  });
  window.aetherWindowFullscreen = vi.fn();
  vi.spyOn(HTMLElement.prototype, "getBoundingClientRect").mockReturnValue({ left: 12, top: 60, width: 800, height: 450, right: 812, bottom: 510, x: 12, y: 60, toJSON: () => "" } as DOMRect);
  useAppStore.setState({ lang: "hu", activeView: "sound", connectionPhase: "connected" });
  useVideoStore.setState({ engine: null, hereToken: 0, stoppedToken: 0, subtitle: "", fullscreen: false, openError: "", toast: null, previews: {}, posters: {}, recent: [], dragVideo: false, shot: { src: "", copied: false }, screens: [], screen: { id: "", name: "", live: false }, askScreen: null, lostScreen: "", lines: null });
  localStorage.removeItem(STORAGE_VIDEO_SCREEN);
  ingest({ type: "video_state", status: "idle", token: 0 });   // új menet: a képernyő nincs eldöntve
  useVideoStore.setState({ engine: null });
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

/** További elem ugyanarra a lapra (a színpad mellé) */
function beside(el: React.ReactElement, run: (box: HTMLElement) => void) {
  const box = document.createElement("div");
  document.body.appendChild(box);
  const r2 = createRoot(box);
  act(() => r2.render(el));
  try { run(box); } finally { act(() => r2.unmount()); box.remove(); }
}
const IMG = "data:image/jpeg;base64,AAAA";
const film = () => start({ duration: 6000, chapters: [{ t: 0, title: "Indulás" }, { t: 3000, title: "Köd" }] });
const media = (m: Record<string, unknown>) =>
  act(() => usePlayerStore.setState({ media: { ...usePlayerStore.getState().media, available: true, playing: false, live: false, position: 0, duration: 6000, can: { ...usePlayerStore.getState().media.can, seek: true }, ...m } }));

const menu = async (item: string) => {
  await act(async () => { q("player-open")!.click(); await vi.advanceTimersByTimeAsync(50); });
  await act(async () => { q(item)!.click(); await vi.advanceTimersByTimeAsync(50); });
};
const type = (id: string, v: string) => act(() => {
  const el = q<HTMLInputElement>(id)!;
  Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, v);
  el.dispatchEvent(new Event("input", { bubbles: true }));
});
const LAPTOP = { id: "0:eDP-1", name: "eDP-1", width: 1920, height: 1080, primary: true, x: 0, y: 0 };
const TV = { id: "1:TV", name: "Nappali tévé", width: 3840, height: 2160, primary: false, x: 1920, y: 0 };
const opened = () => native.filter((n) => n.op === "open").at(-1)!;

describe("videó a Most szól nézetben", () => {
  it("jelút: az éjszakai mód a nevével áll a láncban, a bekapcsolt Limiterrel, amíg a film szólhat", () => {
    const before = useDspStore.getState().modules;
    act(() => useDspStore.setState({ modules: Object.fromEntries(Object.keys(before).map((k) => [k, false])) as typeof before }));
    const path = () => [...q("video-path")!.querySelectorAll("span")].map((x) => x.textContent).slice(1, -1);
    start({ prefs: { night: false } });
    expect(path()).toEqual(["Nincs aktív DSP"]);
    state({ prefs: { night: true }, nightLimiter: true });
    expect(path()).toEqual(["Éjszakai mód", "Limiter"]);
    act(() => useDspStore.setState({ modules: { ...useDspStore.getState().modules, eq: true, compressor: true, limiter: true } }));
    state({ prefs: { night: true } });
    expect(path()).toEqual(["Equalizer", "Éjszakai mód", "Limiter"]);
    state({ prefs: { night: true }, status: "ended" });
    expect(path()).toEqual(["Equalizer", "Kompresszor", "Limiter"]);
    act(() => useDspStore.setState({ modules: before }));
  });
  it("hálózati cím: csak http és https megy ki, a hiba magyarul látszik", async () => {
    expect(["https://a.hu/x.mkv?y=1", "http://1.2.3.4:80/", "file:///etc/passwd", "ftp://a/b", "https://", "http://a b", "/etc/passwd", "javascript:alert(1)"].map(isVideoUrl))
      .toEqual([true, true, false, false, false, false, false, false]);
    window.aetherPickVideoFile = async () => PATH;
    const box = document.createElement("div");
    document.body.appendChild(box);
    const r2 = createRoot(box);
    act(() => r2.render(<PlayerBar />));
    state({ status: "idle", token: 0 });
    await menu("open-url");
    act(() => q("btn-video-url-close")!.click());
    expect(q("dialog-video-url")).toBeNull();
    await menu("open-url");
    type("video-url-input", "file:///etc/passwd");
    act(() => q("btn-video-url-open")!.click());
    expect(q("video-url-bad")).not.toBeNull();
    sent = [];
    type("video-url-input", " https://pelda.hu/film.mkv?kulcs=1 ");
    act(() => q("btn-video-url-open")!.click());
    expect(sent).toEqual([{ type: "queue_play", source: "url", url: "https://pelda.hu/film.mkv?kulcs=1" }]);
    expect(JSON.stringify(useVideoStore.getState())).not.toContain("kulcs");
    act(() => r2.unmount());
    box.remove();
  });

  it("képernyőválasztó: több kijelzőnél a film állva vár; a válasz a motorhoz megy, és elindul", () => {
    useVideoStore.setState({ screens: [LAPTOP, TV] });
    beside(<ScreenChooser />, () => {
      start({ duration: 6138 });
      expect(opened()).toMatchObject({ paused: true });
      expect(q("dialog-video-screen")!.textContent).toContain("Melyik képernyőn menjen a videó?Hajnali vonat · 1:42:18");
      expect(q<HTMLInputElement>("video-screen-1:TV")!.checked).toBe(true);   // nem a fő kijelző az alapválasz
      sent = [];
      click("btn-video-screen-ok");
      expect(sent).toEqual([{ type: "video_set", key: "screen", value: "1:TV" }]);
      expect(native.at(-1)).toEqual({ op: "cmd", token: 7, action: "play" });
      expect(q("dialog-video-screen")).toBeNull();
      ingest({ type: "video_open", token: 8, path: PATH, start: 0, paused: false, screen: "1:TV" });   // a sor következő filmje
      expect(opened()).toMatchObject({ token: 8, paused: false });
      expect(q("dialog-video-screen")).toBeNull();
    });
  });

  it("képernyőválasztó: Esc és hosszú tétlenség után az ablakban indul; máshonnan indítva nem áll az útjában", () => {
    useVideoStore.setState({ screens: [LAPTOP, TV] });
    beside(<ScreenChooser />, () => {
      const plays = () => native.filter((n) => n.op === "cmd" && n.action === "play").length;
      start();
      act(() => { q("dialog-video-screen")!.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape", bubbles: true, cancelable: true })); });
      expect([q("dialog-video-screen"), plays(), sent.some((m) => m.key === "screen")]).toEqual([null, 1, false]);
      state({ status: "idle", token: 0 });
      start();
      act(() => vi.advanceTimersByTime(ASK_IDLE_MS - 100));
      expect(q("dialog-video-screen")).not.toBeNull();
      act(() => vi.advanceTimersByTime(200));
      expect([q("dialog-video-screen"), plays()]).toEqual([null, 2]);
      state({ status: "idle", token: 0 });
      start();
      ingest({ type: "video_cmd", token: 7, action: "play", position: 0 });   // telefonról
      expect(q("dialog-video-screen")).toBeNull();
    });
  });

  it("megjegyzett képernyő: nem kérdez; a kijelzőt a neve azonosítja, nem a sorszáma", () => {
    useVideoStore.setState({ screens: [LAPTOP, TV] });
    beside(<ScreenChooser />, () => {
      start();
      click("video-screen-remember");
      click("btn-video-screen-ok");
      state({ status: "idle", token: 0 });
      useVideoStore.setState({ screens: [{ ...TV, id: "0:TV" }, { ...LAPTOP, id: "1:eDP-1" }] });
      sent = [];
      start();
      expect(q("dialog-video-screen")).toBeNull();
      expect(opened()).toMatchObject({ paused: false });
      expect(sent).toContainEqual({ type: "video_set", key: "screen", value: "0:TV" });
      state({ status: "idle", token: 0 });
      useVideoStore.setState({ screens: [LAPTOP, { ...TV, id: "1:X", name: "Másik" }] });   // a megjegyzett nincs itt
      start();
      expect(q("dialog-video-screen")).not.toBeNull();
    });
  });

  it("másik képernyőn: kártya az ablakban, a gombok maradnak; a kihúzott kijelzőnél visszajön és megáll", () => {
    useVideoStore.setState({ screens: [LAPTOP, TV] });
    localStorage.setItem(STORAGE_VIDEO_SCREEN, '"window"');
    start();
    sent = [];
    nativeEvent({ event: "screen", id: "1:TV", name: "Nappali tévé", live: true });
    expect(sent).toContainEqual({ type: "video_event", token: 7, event: "view", fullscreen: false, screen: "1:TV" });
    expect(q("video-elsewhere")!.textContent).toContain("A videó itt megy: Nappali tévé3840 × 2160");
    expect(q("video-surface")).not.toBeNull();   // élő kis kép
    act(() => vi.advanceTimersByTime(VIDEO_IDLE_MS + 10));
    expect(q("btn-video-subs")).not.toBeNull();
    key("f");
    expect(q("video-fullscreen")).toBeNull();
    click("btn-video-back");
    expect(sent.at(-1)).toEqual({ type: "video_set", key: "screen", value: "" });
    nativeEvent({ event: "key", key: "Escape" });
    expect(sent.at(-1)).toEqual({ type: "video_set", key: "screen", value: "" });
    nativeEvent({ event: "screen", id: "", name: "", live: true });
    nativeEvent({ event: "screen_lost", name: "Nappali tévé" });
    expect(q("video-screen-lost")!.textContent).toBe("Nappali tévé már nem elérhető. A videó itt folytatható.");
    expect(sent.at(-1)).toMatchObject({ type: "media", action: "pause" });
    nativeEvent({ event: "screen_lost", number: 2, name: "" });
    expect(q("video-screen-lost")!.textContent).toContain("2. képernyő már nem elérhető");
    nativeEvent({ event: "screen", id: "1:TV", name: "Nappali tévé", live: false });
    expect(q("video-surface")).toBeNull();
  });

  it("„Igazítás hallás után”: a hallott sor a mostani pillanathoz kerül; visszavonható", () => {
    start({ sid: 1, settings: { subDelayMs: -300 } });
    act(() => usePlayerStore.setState({ media: { ...usePlayerStore.getState().media, position: 100, duration: 6000, playing: false } }));
    click("btn-video-subs");
    click("btn-video-align");
    expect(native.at(-1)).toEqual({ op: "lines" });
    nativeEvent({ event: "lines", token: 7, from: 55, to: 175, lines: [{ t: 95, text: "Hallod a váltót?" }, { t: 101, text: "A ködben" }] });
    expect(q("video-line-0")!.getAttribute("aria-current")).toBe("true");
    click("video-line-1");
    expect(sent.at(-1)).toEqual({ type: "video_set", key: "subDelayMs", value: Math.round((100 - REACTION_S - 101) * 10) * 100 });
    state({ sid: 1, settings: { subDelayMs: -1400 } });
    expect(q("video-aligned")!.textContent).toContain("Igazítva: −1,4 mp");
    click("btn-video-align-undo");
    expect(sent.at(-1)).toEqual({ type: "video_set", key: "subDelayMs", value: -300 });
    nativeEvent({ event: "lines", token: 7, from: 0, to: 0, lines: [] });
    expect(q("video-align-none")).not.toBeNull();
    key("Escape");
    expect(q("video-panel-align")).toBeNull();
  });

  it("Beszéd és Mélysugárzó: csak 5.1-nél, elengedéskor egyszer küld; a mélysugárzó alapállása „Ki”", () => {
    const tracks = [{ id: 1, kind: "audio", channels: 6 }, { id: 2, kind: "audio", channels: 2 }] as VideoStateMessage["tracks"];
    start({ aid: 2, tracks });
    click("btn-video-audio");
    expect(q("video-speech")).toBeNull();
    state({ aid: 1, tracks });
    expect([q("video-speech-value")!.textContent, q("video-lfe-value")!.textContent]).toEqual(["0 dB", "Ki"]);
    expect(q("video-boost")).toBeNull();
    sent = [];
    [1, 2, 3].forEach((v) => type("video-speech", String(v)));
    expect([q("video-speech-value")!.textContent, sent.length]).toEqual(["+3 dB", 0]);
    act(() => { q("video-speech")!.dispatchEvent(new Event("pointerup", { bubbles: true })); });
    expect(sent).toEqual([{ type: "video_set", key: "centerDb", value: 3 }]);
    state({ aid: 1, tracks, settings: { centerDb: 3, lfeDb: 0 } });
    expect(q("video-lfe-value")!.textContent).toBe("0 dB");
    type("video-lfe", "-13");
    act(() => { q("video-lfe")!.dispatchEvent(new Event("pointerup", { bubbles: true })); });
    expect(sent.at(-1)).toEqual({ type: "video_set", key: "lfeDb", value: -100 });
  });

  it("túlvezérelt 5.1-es hang: kikapcsolt Limiternél a lap emelés nélkül is ajánlja, és egy gombbal bekapcsolható", () => {
    const tracks = [{ id: 1, kind: "audio", channels: 6 }, { id: 2, kind: "audio", channels: 2 }] as VideoStateMessage["tracks"];
    act(() => useDspStore.setState((s) => ({ modules: { ...s.modules, limiter: false } })));
    start({ aid: 1, tracks });
    click("btn-video-audio");
    expect(q("video-too-loud")).toBeNull();   // amíg a csúcs nem ment túl, nincs ajánlás
    state({ aid: 1, tracks, tooLoud: true });
    expect(q("video-too-loud")!.textContent).toContain("A Limiter ettől véd.");
    state({ aid: 1, tracks, tooLoud: true, settings: { centerDb: 3 } });
    expect(q("video-boost")).toBeNull();   // a két figyelmeztetés közül egy elég
    state({ aid: 2, tracks, tooLoud: true });
    expect(q("video-too-loud")).toBeNull();   // sztereó sávnál nincs lekeverés
    state({ aid: 1, tracks, tooLoud: true });
    click("btn-video-limiter");
    expect(useDspStore.getState().modules.limiter).toBe(true);
    expect(q("video-too-loud")).toBeNull();
  });

  it("lassú H.264-dekóder: gomb a kodeklaphoz, de csak mért lemaradásnál, és csak Fedorán", () => {
    const megy = (slowDecoder: boolean, codecGuide: "" | "fedora", avsyncMs: number) => {
      act(() => useVideoStore.setState({ codecGuide }));
      start();
      nativeEvent({ token: 7, event: "loaded", container: "matroska", bytes: 1e9, slowDecoder });
      for (let i = 0; i < 20; i++) nativeEvent({ token: 7, event: "position", position: i / 4, playing: true, avsyncMs, dropped: 0, frame: i * 6, wait: "" });
    };
    megy(true, "fedora", 5);
    expect(q("video-slow")).toBeNull();   // a lassú dekóder is bírja ezt a filmet: nincs jelzés
    megy(false, "fedora", 900);
    expect(q("video-slow")).not.toBeNull();
    expect(q("btn-codec-guide-slow")).toBeNull();   // a gép lassú, nem a dekóder
    megy(true, "", 900);
    expect(q("btn-codec-guide-slow")).toBeNull();   // máshol a két parancs nem segít
    megy(true, "fedora", 900);
    expect(q("video-slow")!.textContent).toContain("a kép elmaradhat a hangtól");
    expect(q("btn-codec-guide-slow")!.textContent).toBe("H.264: mit tehetek?");
    click("btn-codec-guide-slow");
    const lap = document.querySelector('[data-testid="dialog-codec-guide"]')!;
    expect(lap.querySelector("h3")!.textContent).toBe("A H.264-dekóder lassú ehhez a filmhez");
    expect([...lap.querySelectorAll("code")].map((c) => c.textContent)).toEqual([...FEDORA_COMMANDS]);
    act(() => lap.querySelector<HTMLButtonElement>('[data-testid="btn-codec-back"]')!.click());
    expect(document.querySelector('[data-testid="codec-guide"]')).toBeNull();
    act(() => useVideoStore.setState({ codecGuide: "" }));
  });

  it("akadozás a szűkített H.264-dekóderrel: nem a gépet hibáztatja", () => {
    start();
    nativeEvent({ token: 7, event: "loaded", container: "matroska", bytes: 1e9, slowDecoder: true });
    for (let i = 0; i < 20; i++) nativeEvent({ token: 7, event: "position", position: i / 4, playing: true, avsyncMs: 1, dropped: i * 2, frame: i * 6, wait: "" });
    expect(q("video-slow")!.textContent).toContain("a rendszer H.264-dekódere lassú hozzá");
    expect(q("video-slow")!.textContent).not.toContain("a gép nem bírja");
  });

  it("idővonal: fejezetjelek, rámutatásra kis kép az időponttal; egy helyet egyszer kér", () => {
    film();
    media({});
    beside(<PlayerBar />, () => {
      const line = q("video-timeline")!;
      expect(line.querySelectorAll('[data-testid="video-chapter-mark"]').length).toBe(1);   // a film eleje nem jel
      const point = (x: number) => act(() => { line.dispatchEvent(new MouseEvent("pointermove", { bubbles: true, clientX: x })); });
      point(12 + 6.5 + 787 * 0.75);
      expect(q("video-preview")!.textContent).toBe("1:15:00Köd");
      const asked = () => native.filter((n) => n.op === "preview");
      expect(asked()).toEqual([{ op: "preview", t: 4500 }]);
      nativeEvent({ event: "preview", token: 7, t: 4500, src: IMG });
      expect(q("video-preview")!.querySelector("img")!.getAttribute("src")).toBe(IMG);
      point(12 + 6.5 + 787 * 0.751);
      expect(asked().length).toBe(1);
      nativeEvent({ event: "preview", token: 6, t: 0, src: IMG });   // az előző film késő képe
      expect(Object.keys(useVideoStore.getState().previews)).toEqual(["4500.0"]);
      expect(sent.some((m) => m.event === "preview")).toBe(false);
    });
  });

  it("ugrás beírt időpontra: csak filmnél; Enter ugrik, Esc visszalép, hibás érték marad", () => {
    expect([parseTime("0:38:04"), parseTime("38:04"), parseTime("90"), parseTime("1,5"), parseTime("a:b"), parseTime("")]).toEqual([2284, 2284, 90, 1.5, null, null]);
    media({});
    beside(<PlayerBar />, () => {
      expect(q("player-pos")!.tagName).toBe("SPAN");   // zenénél a régi
      expect(q("video-timeline")).toBeNull();
      film();
      const type = (v: string) => act(() => {
        const el = q<HTMLInputElement>("player-pos-input")!;
        Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, v);
        el.dispatchEvent(new Event("input", { bubbles: true }));
      });
      const press = (k: string) => act(() => { q("player-pos-input")!.dispatchEvent(new KeyboardEvent("keydown", { key: k, bubbles: true })); });
      click("player-pos");
      type("0:38:x");
      press("Enter");
      expect(q("player-pos-input")!.getAttribute("aria-invalid")).toBe("true");
      sent = [];
      type("0:38:04");
      press("Enter");
      expect(sent.at(-1)).toMatchObject({ type: "media", action: "seek", position: 2284 });
      click("player-pos");
      press("Escape");
      expect(q("player-pos-input")).toBeNull();
    });
  });

  it("„Folytatás” sor: a félbehagyott, elérhető film; ami épp megy, az nem", () => {
    const item = (id: string, extra = {}) => ({ id, title: id, duration: 6138, position: 2284, available: true, ...extra });
    state({ status: "idle", token: 0 });
    expect(listAsked).toBeGreaterThan(0);
    ingest({ type: "video_list", items: [item("v_a", { available: false }), item("v_b", { position: 0 }), item("v_c", { title: "Hajnali vonat" }), item("v_d", { title: "Másik", position: 4000 })] });
    media({ title: "Zene" });   // zene közben a sor panelján van; ha nem szól semmi, a színpadon (megnyitas.test.tsx)
    beside(<QueuePanel />, () => {
      expect(q("btn-video-resume-row")!.textContent).toBe("FolytatásHátravan 1 óra 5 percHajnali vonat");
      expect(native.filter((n) => n.op === "poster")).toEqual([{ op: "poster", ids: ["v_c"] }]);
      nativeEvent({ event: "poster", id: "v_c", src: IMG });
      expect(q("video-thumb")!.querySelector("img")).not.toBeNull();
      sent = [];
      click("btn-video-resume-row");
      expect(sent.at(-1)).toEqual({ type: "queue_play", source: "videos", ids: ["v_c"] });
      state({ id: "v_c" });
      expect(q("btn-video-resume-row")!.textContent).toContain("Másik");
    });
  });

  it("ráhúzás: csak videónál van célterület; az útvonalat a natív rész adja", () => {
    beside(<VideoDrop />, () => {
      nativeEvent({ event: "drag", video: false });
      const other = (types: string[]) => {
        const e = new Event("drop", { cancelable: true }) as Event & { dataTransfer?: unknown };
        e.dataTransfer = { types, dropEffect: "copy" };
        act(() => { window.dispatchEvent(e); });
        return e.defaultPrevented;
      };
      expect([other(["Files"]), other(["text/plain"])]).toEqual([true, false]);   // idegen fájl nem veszi át az ablak helyét
      expect(q("video-drop")).toBeNull();
      expect(native.some((n) => n.op === "drop")).toBe(false);
      // zenét is átadó ablaknál a fel nem ismert típus (DSD) célterület nélkül is az ablakhoz kerül; a húzott hivatkozás nem
      act(() => useVideoStore.setState({ audioDrop: true }));
      expect(other(["text/uri-list"])).toBe(true);
      expect(native.some((n) => n.op === "drop")).toBe(false);
      expect(other(["Files"])).toBe(true);
      expect(native.filter((n) => n.op === "drop")).toHaveLength(1);
      // húzás közben az ismeretlen típus célterületet kap, semleges felirattal; a kép és a szöveg nem
      const over = (type: string) => {
        const e = new Event("dragover", { cancelable: true }) as Event & { dataTransfer?: unknown };
        e.dataTransfer = { types: ["Files"], items: [{ kind: "file", type }], dropEffect: "copy" };
        act(() => { window.dispatchEvent(e); });
        return q("video-drop")?.textContent;
      };
      expect([over("image/png"), over("text/plain"), over("")]).toEqual([undefined, undefined, "Megnyitás"]);
      act(() => { window.dispatchEvent(new Event("drop", { cancelable: true })); });
      expect(native.filter((n) => n.op === "drop")).toHaveLength(2);
      expect(q("video-drop")).toBeNull();
      act(() => useVideoStore.setState({ audioDrop: false }));
      expect(over("")).toBeUndefined();
      nativeEvent({ event: "drag", video: true });
      expect(q("video-drop")!.textContent).toBe("Engedd el a lejátszáshoz");
      act(() => { window.dispatchEvent(new Event("drop", { cancelable: true })); });
      expect(native.at(-1)).toEqual({ op: "drop" });
      expect(q("video-drop")).toBeNull();
      nativeEvent({ event: "drop", paths: [PATH] });
      expect(sent.at(-1)).toEqual({ type: "queue_play", source: "files", paths: [PATH] });
      expect(native.at(-1)).toEqual({ op: "learn", paths: [PATH] });
    });
  });

  it("várakozás: „Hang előkészítése…” csak akkor, ha a natív rész szerint a hangra vár", () => {
    start();
    const tick = (wait: string) => nativeEvent({ token: 7, event: "position", position: 5, playing: true, wait });
    tick("");
    expect(q("video-wait")).toBeNull();
    tick("audio");
    expect(q("video-wait")!.textContent).toBe("Hang előkészítése…");
    tick("cache");
    expect(q("video-wait")!.textContent).toBe("Betöltés…");
    tick("");
    expect(q("video-wait")).toBeNull();
  });

  it("pillanatkép: kis kép és másolás a vágólapra, a tényleges eredménnyel", () => {
    start();
    nativeEvent({ token: 7, event: "snapshot", ok: true, where: "pictures" });
    expect(q("btn-video-copy")).toBeNull();
    nativeEvent({ event: "shot", src: IMG });
    click("btn-video-copy");
    expect(native.at(-1)).toEqual({ op: "copy" });
    expect(q("video-toast")!.textContent).toContain("Mentve a Képek mappába");
    nativeEvent({ event: "copied", ok: true });
    expect(q("video-toast")!.textContent).toBe("A kép a vágólapon van");
  });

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
    state({ hwdec: "d3d11va", gpu: "Próbakártya" });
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
    expect(q("video-subtitle")!.dataset.raised).toBe("1");
    act(() => vi.advanceTimersByTime(VIDEO_IDLE_MS + 10));
    expect(q("video-controls")!.dataset.hidden).toBe("true");
    expect(q("video-subtitle")!.dataset.raised).toBe("0");
    expect(native.filter((n) => n.op === "lift").at(-1)).toEqual({ op: "lift", px: 0 });
    state({ status: "paused", playing: false });
    expect(q("video-controls")!.dataset.hidden).toBe("false");
    expect(q("video-subtitle")!.dataset.raised).toBe("2");   // szünetben a képkocka-léptető fölé
    expect(native.filter((n) => n.op === "lift").at(-1)).toEqual({ op: "lift", px: 112 });
  });

  it("feliratválasztó: a sávok neve, a választás a motorhoz megy, az állapot a motoré", () => {
    start();
    click("btn-video-subs");
    const rows = [...q("video-panel-subs")!.querySelectorAll(".aq-vid-row")];
    expect(rows.map((r) => r.textContent)).toEqual(["Ki", "Magyar", "Angol (SDH)"]);
    sent = [];
    click("video-sub-2");
    expect(sent).toEqual([{ type: "video_set", key: "sid", value: 2 }]);
    expect(q("video-sub--1")!.getAttribute("aria-checked")).toBe("true");
    state({ sid: 2 });
    expect(q("video-sub-2")!.getAttribute("aria-checked")).toBe("true");
    key("Escape");
    expect(q("video-panel-subs")).toBeNull();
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

  it.each([true, false])("teljes képernyő: a következő résznél is megmarad, villanás nélkül (a megnyitás ér ide előbb: %s)", (openFirst) => {
    const media = (playing: boolean) => act(() => usePlayerStore.setState((s) => ({ media: { ...s.media, available: true, playing } })));
    start();
    media(true);
    key("f");
    act(() => vi.advanceTimersByTime(3100));
    const dialog = q("video-fullscreen")!;
    const idle = () => q("video-fullscreen")!.getAttribute("data-idle");
    expect(idle()).toBe("true");
    vi.mocked(window.aetherWindowFullscreen!).mockClear();
    native = [];
    state({ status: "ended", playing: false });
    media(false);
    act(() => vi.advanceTimersByTime(200));
    const steps = [
      () => ingest({ type: "video_open", token: 8, path: PATH, start: 0, paused: false, device: "aqulify_sink", aid: 0, sid: 0, screen: "" }),
      () => state({ token: 8, status: "opening", title: "Hajnali vonat 2", playing: false, tracks: [] }),
    ];
    if (!openFirst) steps.reverse();
    steps[0]!();
    expect(q("video-fullscreen")).toBe(dialog);
    act(() => vi.advanceTimersByTime(100));
    steps[1]!();
    act(() => vi.advanceTimersByTime(500));
    state({ token: 8, title: "Hajnali vonat 2" });
    media(true);
    act(() => vi.advanceTimersByTime(1500));
    expect(q("video-fullscreen")).toBe(dialog);   // ugyanaz a réteg, nem épült újra
    expect(idle()).toBe("true");   // a vezérlősáv nem villant fel
    expect(window.aetherWindowFullscreen).not.toHaveBeenCalled();
    expect(native.some((n) => n.op === "rect")).toBe(false);   // a kép helye sem mozdult
    expect(document.documentElement.getAttribute("data-video")).toBe("full");
    media(false);   // valódi megállásnál a sáv előjön
    act(() => vi.advanceTimersByTime(1300));
    expect(idle()).not.toBe("true");
    state({ token: 8, status: "error", error: "not_media", playing: false });
    expect(q("video-fullscreen")).toBeNull();
  });

  describe("„Következő rész” kártya", () => {
    const QUEUE = [1, 2, 3].map((n) => ({ id: `v_${n}`, title: `Hajnali vonat S01E0${n}`, kind: "video" as const }));
    const status = (nextEpisode?: number) => act(() => useSystemStore.setState((s) => ({ lastStatus: { ...s.lastStatus, queue: { index: 0, count: 3, nextEpisode } } as never })));
    const at = (left: number, playing = true, duration = 1200, title = "Hajnali vonat") => act(() => {
      usePlayerStore.setState((s) => ({ media: { ...s.media, available: true, title, playing, position: duration - left, positionAtMs: Date.now(), duration } }));
      vi.advanceTimersByTime(250);
    });
    const card = () => q("video-next-part");
    const begin = (duration = 1200) => {
      at(duration, true, duration);
      act(() => usePlayerStore.setState({ queueItems: QUEUE as never }));
      start({ duration });
      status(1);
    };
    afterEach(() => act(() => { usePlayerStore.setState({ queueItems: [] }); useSystemStore.setState({ lastStatus: null }); }));

    it("az utolsó tíz másodpercben jön elő, számol, és a film végén a következő megnyitásáig ott marad; a felirat kitér előle", () => {
      begin();
      at(30);
      expect(card()).toBeNull();
      at(9.9);
      expect(card()!.textContent).toContain("Hajnali vonat S01E02");
      expect(card()!.textContent).toContain("10 mp múlva indul");
      expect(document.activeElement).toBe(document.body);   // fókuszt nem kér, a szóköz a lejátszásé marad
      nativeEvent({ event: "subtitle", token: 7, text: "Holnap?" });
      expect(q("video-subtitle")!.dataset.beside).toBe("true");
      act(() => vi.advanceTimersByTime(4000));
      expect(card()!.textContent).toContain("6 mp múlva indul");
      state({ duration: 1200, status: "ended", playing: false });
      expect(card()).not.toBeNull();
      state({ token: 8, status: "opening", playing: false });
      expect(card()).toBeNull();
    });

    it("csak ha magától indulna; szünetben, rövid filmnél és a legvégére tekerve nem villan fel", () => {
      begin();
      status(undefined);   // utolsó rész, „Megállás a film végén” vagy elalvásidőzítő: a motor nem ad sorszámot
      at(8);
      expect(card()).toBeNull();
      at(60);
      status(1);
      at(2);
      expect(card()).toBeNull();
      at(8);
      expect(card()).not.toBeNull();
      at(1);
      expect(card()).not.toBeNull();   // ha már látszik, a végéig marad
      state({ duration: 1200, status: "paused", playing: false });
      expect(card()).toBeNull();
      state({ duration: 1200 });
      at(60);
      expect(card()).toBeNull();   // visszatekerve eltűnik
      state({ duration: 20 });
      at(8, true, 20);
      expect(card()).toBeNull();
    });

    it("részváltás után az előző film végének helye nem hozza elő", () => {
      begin();
      at(5, true, 1200, "Hajnali vonat S01E00");
      expect(card()).toBeNull();
      at(5);
      expect(card()).not.toBeNull();
    });

    it("„Lejátszás most” a következő részre ugrik, a „Mégse” csak erre a filmre szól", () => {
      begin();
      at(9);
      sent = [];
      click("btn-next-part-now");
      click("btn-next-part-cancel");
      expect(sent).toContainEqual({ type: "queue_jump", index: 1 });
      expect(sent).toContainEqual({ type: "stop_after", mode: "item", only: true });
      status(undefined);
      expect(card()).toBeNull();
    });

    it("teljes képernyőn is ott van", () => {
      begin();
      key("f");
      at(9);
      expect(q("video-fullscreen")!.contains(card())).toBe(true);
    });
  });

  it("teljes képernyőn az Esc előbb a feliratmenüt zárja be", () => {
    start();
    key("f");
    click("btn-video-subs");
    key("Escape");
    expect(q("video-panel-subs")).toBeNull();
    expect(q("video-fullscreen")).not.toBeNull();
    key("Escape");
    expect(q("video-fullscreen")).toBeNull();
  });

  it("hiba: megmondja, mi hiányzik, és továbbléphet a sorban", () => {
    act(() => usePlayerStore.setState({ queueIndex: 0, queueCount: 2 }));
    start({ status: "error", error: "no_decoder", codec: "hevc", playing: false });
    expect(q("video-message")!.textContent).toContain("Ezt a videóformátumot itt nem tudjuk lejátszani: hiányzik hozzá a dekóder (H.265).");
    expect(document.documentElement.hasAttribute("data-video")).toBe(false);
    sent = [];
    click("btn-video-next");
    expect(sent).toContainEqual({ type: "queue_jump", index: 1 });
    expect(codecName("eac3")).toBe("E-AC-3");
  });

  it("film közben eltűnt meghajtó: megmondja, hogy onnan folytatható", () => {
    start();
    nativeEvent({ token: 7, event: "error", code: "read", position: 90 });
    expect(q("video-message")!.textContent).toBe("Hajnali vonat");   // a motor válaszáig nem állít valótlant
    state({ status: "error", error: "read", playing: false });
    expect(q("video-message")!.textContent).toContain("A Lejátszás gomb onnan folytatja, ahol tartott.");
  });

  it("a film adatai alatt ugyanaz a feldolgozáslista áll, mint a DSP-sávban: az új modulok és a Mélyvágás is", () => {
    const elotte = useDspStore.getState();
    act(() => useDspStore.setState((s) => ({
      modules: { ...s.modules, harmonics: true, compressor: true, mono: false },
      monoBass: { ...s.monoBass, subsonicHz: 30, subMode: 1 },
    })));
    start();
    const kartya = document.querySelector(".aq-vid-info")!.textContent!;
    for (const nev of ["Felharmonikusok", "Kompresszor", "Mélyvágás"]) expect(kartya).toContain(nev);
    act(() => useDspStore.setState({ modules: elotte.modules, monoBass: elotte.monoBass }));
  });

  it("a lekeverés csúszkáin a dupla kattintás az alapértékre állít: Beszéd 0 dB, Mélysugárzó Ki", () => {
    start({ aid: 1, tracks: [{ id: 1, kind: "audio", lang: "hun", channels: 6 }], settings: { centerDb: 5, lfeDb: -3 } });
    click("btn-video-audio");
    for (const [id, key, value] of [["video-speech", "centerDb", 0], ["video-lfe", "lfeDb", -100]] as const) {
      act(() => { q(id)!.dispatchEvent(new MouseEvent("dblclick", { bubbles: true })); });
      expect(sent.at(-1)).toEqual({ type: "video_set", key, value });
    }
    expect(q("video-lfe")!.title).toContain("Ki");
  });

  it("hiányzó lejátszókönyvtárnál a felirat a csomag nevét és a teendőt is megmondja, minden nyelven", () => {
    start({ status: "error", playing: false, error: "no_player" });
    const szoveg = q("video-message")!.textContent!;
    for (const x of ["libmpv", "mpv-libs (Fedora)", "libmpv2 (Debian, Ubuntu)", "mpv (Arch)", "indítsd újra"]) expect(szoveg).toContain(x);
    for (const f of fs.readdirSync(path.resolve(__dirname, "../../i18n/gui"))) {
      const uzenet = JSON.parse(fs.readFileSync(path.resolve(__dirname, "../../i18n/gui", f), "utf8"))["video.err.noPlayer"] as string;
      expect(uzenet, f).toContain("mpv-libs (Fedora), libmpv2 (Debian, Ubuntu), mpv (Arch)");
    }
  });

  it("fedorás kodeklap: csak ott, csak pótolható dekódernél; a hiányzó dekódert nevezi meg, a másolás visszajelez", async () => {
    const hiba = (codec: string, codecGuide: "" | "fedora") => {
      act(() => useVideoStore.setState({ codecGuide }));
      start({ status: "error", playing: false, error: "no_decoder", codec });
    };
    hiba("hevc", "");
    expect(q("btn-codec-guide")).toBeNull();
    hiba("cinepak", "fedora");
    expect(q("btn-codec-guide")).toBeNull();
    hiba("hevc", "fedora");
    expect(q("btn-codec-guide")!.textContent).toBe("H.265: mit tehetek?");
    click("btn-codec-guide");
    expect(q("codec-guide")!.querySelector("h3")!.textContent).toBe("Ehhez a filmhez hiányzik a dekóder: H.265");
    expect([q("codec-cmd-1")!.textContent, q("codec-cmd-2")!.textContent]).toEqual([...FEDORA_COMMANDS]);
    // a parancs csak a vágólapra megy, máshová nem
    native.length = 0; sent.length = 0;
    window.aqVideoNative = vi.fn(async (r: Record<string, unknown>) => { native.push(r); return { ok: true }; });
    await act(async () => { q("btn-codec-copy-2")!.click(); await vi.advanceTimersByTimeAsync(10); });
    expect(native).toEqual([{ op: "copytext", text: FEDORA_COMMANDS[1] }]);
    expect(sent).toEqual([]);
    expect(q("btn-codec-copy-2")!.textContent).toBe("Másolva");
    expect(q("btn-codec-copy-1")!.textContent).toBe("Másolás");
    // ha egyik út sem megy, kimondja, és kijelöli a parancsot
    window.aqVideoNative = vi.fn(async () => null);
    await act(async () => { q("btn-codec-copy-1")!.click(); await vi.advanceTimersByTimeAsync(10); });
    expect(q("codec-guide")!.textContent).toContain("Ctrl+C-vel másolható");
    click("btn-codec-back");
    expect(q("codec-guide")).toBeNull();
    // új hiba nem nyitja ki magától
    click("btn-codec-guide");
    ingest({ type: "video_open", token: 8, path: PATH, start: 0, paused: false, device: "aqulify_sink", aid: 0, sid: 0, screen: "" });
    state({ token: 8, status: "error", playing: false, error: "no_decoder", codec: "h264" });
    expect(q("codec-guide")).toBeNull();
    expect(q("btn-codec-guide")!.textContent).toBe("H.264: mit tehetek?");
    act(() => useVideoStore.setState({ codecGuide: "" }));
  });

  it("fedorás kodeklap a hanghoz: csak akkor, ha egyik hangsáv sem megy, és a hangot nevezi meg", () => {
    const sav = (id: number, codec: string, playable?: false) => ({ id, kind: "audio", codec, channels: 6, ...(playable === false ? { playable } : {}) });
    const nyit = (tracks: unknown[], codecGuide: "" | "fedora") => {
      act(() => useVideoStore.setState({ codecGuide }));
      start({ aid: 0, tracks: tracks as VideoStateMessage["tracks"] });
    };
    nyit([sav(1, "eac3", false)], "");
    expect(q("video-no-audio")).not.toBeNull();
    expect(q("btn-codec-guide-sound")).toBeNull();   // máshol a két parancs nem segít
    nyit([sav(1, "eac3", false), sav(2, "ac3")], "fedora");
    expect(q("btn-codec-guide-sound")).toBeNull();   // van lejátszható sáv
    nyit([sav(1, "cook", false)], "fedora");
    expect(q("btn-codec-guide-sound")).toBeNull();   // ezt a teljes készlet sem pótolja biztosan
    nyit([sav(1, "eac3", false)], "fedora");
    expect(q("btn-codec-guide-sound")!.textContent).toBe("E-AC-3: mit tehetek?");
    click("btn-codec-guide-sound");
    const lap = document.querySelector('[data-testid="dialog-codec-guide"]')!;
    expect(lap.querySelector("h3")!.textContent).toBe("A film hangjához hiányzik a dekóder: E-AC-3");
    expect(lap.textContent).not.toContain("H.265");
    expect([...lap.querySelectorAll("code")].map((c) => c.textContent)).toEqual([...FEDORA_COMMANDS]);
    act(() => lap.querySelector<HTMLButtonElement>('[data-testid="btn-codec-back"]')!.click());
    expect(document.querySelector('[data-testid="codec-guide"]')).toBeNull();
    act(() => useVideoStore.setState({ codecGuide: "" }));
  });

  it("a rendszer útmutatója a lapé: a motornak küldött bejelentkezésben nincs benne", async () => {
    window.aqVideoNative = vi.fn(async () => ({ ready: true, mpv: "", decoders: [], screens: [], codecGuide: "fedora" }));
    await act(async () => { useVideoStore.getState().onConnected(); await vi.advanceTimersByTimeAsync(10); });
    expect(useVideoStore.getState().codecGuide).toBe("fedora");
    const host = sent.find((m) => m.type === "video_host")!;
    expect(host).toBeDefined();
    expect("codecGuide" in host).toBe(false);
    act(() => useVideoStore.setState({ codecGuide: "" }));
  });

  it("más nézetből indított, sikertelen megnyitás is a Most szól nézetre visz, ahol az ok olvasható", () => {
    for (const [error, view] of [["no_player", "cover"], ["not_video", "cover"], ["bad_url", "sound"], ["unknown", "sound"]] as const) {
      act(() => useAppStore.getState().setActiveView("sound"));
      act(() => useVideoStore.getState().openFiles([PATH]));
      ingest({ type: "queue_result", ok: false, error });
      expect(useAppStore.getState().activeView, error).toBe(view);
    }
    act(() => useAppStore.getState().setActiveView("cover"));
  });

  it("a jelút film közben soha nem „Bitpontos”, érintetlen láncnál sem", () => {
    act(() => useSystemStore.setState({ lastStatus: { type: "status", path: { transparent: true }, volume: { level: 1, muted: false } } as never }));
    expect(document.querySelector(".aq-np-dsp-card")!.textContent).toContain("Bitpontos");
    start({ acodec: "aac" });
    const text = document.querySelector(".aq-vid-info")!.textContent!;
    expect(text).not.toContain("Bitpontos");
    expect(text).toContain("Videó · AAC");
  });

  it("lapok: egyszerre egy; a kérés a motorhoz megy, a kijelölt állás a motor visszajelzése", () => {
    start({ chapters: [{ t: 0, title: "Indulás" }, { t: 60, title: "" }], aid: 1, tracks: [{ id: 1, kind: "audio", lang: "hun", channels: 6 }], settings: { speed: 1.5, audioDelayMs: 50 } });
    act(() => usePlayerStore.setState({ media: { ...usePlayerStore.getState().media, position: 70, playing: false } }));
    const last = () => sent.at(-1);
    click("btn-video-audio");
    expect(q("video-audio-1")!.textContent).toBe("Magyar 5.1");
    expect(q("video-downmix")).not.toBeNull();
    expect(q("video-audiodelay-value")!.textContent).toBe("+0,05 mp");
    click("video-audiodelay-minus");
    expect(last()).toEqual({ type: "video_set", key: "audioDelayMs", value: 0 });
    click("btn-video-picture");
    expect(q("video-panel-audio")).toBeNull();
    expect(q("video-speed-1.5")!.getAttribute("aria-checked")).toBe("true");
    click("video-speed-2");
    expect(last()).toEqual({ type: "video_set", key: "speed", value: 2 });
    expect(q("video-speed-1.5")!.getAttribute("aria-checked")).toBe("true");
    click("video-rotate-left");
    expect(last()).toEqual({ type: "video_set", key: "rotate", value: 270 });
    click("video-aspect-fill");
    expect(last()).toEqual({ type: "video_set", key: "aspect", value: "fill" });
    click("btn-video-chapters");
    expect(q("video-chapter-1")!.textContent).toBe("1:002. fejezet");
    expect(q("video-chapter-1")!.getAttribute("aria-checked")).toBe("true");
    click("video-chapter-0");
    expect(last()).toEqual({ type: "video_set", key: "chapter", value: 0 });
    act(() => { document.body.dispatchEvent(new Event("pointerdown", { bubbles: true })); });
    expect(q("video-panel-chapters")).toBeNull();
  });

  it("felirat: méret, hely és időzítés; nyitott lapnál oldalra tér ki; külső fájlt a natív rész nyit", () => {
    start({ settings: { subScale: 1.3, subPos: 8, subDelayMs: -300 } });
    nativeEvent({ token: 7, event: "subtitle", text: "Sor" });
    const sub = q("video-subtitle")!;
    expect([sub.dataset.top, sub.dataset.beside, sub.style.getPropertyValue("--sub-scale")]).toEqual(["true", "false", "1.3"]);
    click("btn-video-subs");
    expect(q("video-subtitle")!.dataset.beside).toBe("true");
    expect(q("video-subdelay-value")!.textContent).toBe("−0,3 mp");
    click("video-subdelay-plus");
    expect(sent.at(-1)).toEqual({ type: "video_set", key: "subDelayMs", value: -200 });
    click("btn-video-subfile");
    expect(native.at(-1)).toEqual({ op: "subfile" });
    nativeEvent({ token: 7, event: "subfile", ok: false });
    expect(q("video-toast")!.textContent).toContain("nem sikerült megnyitni");
  });

  it("nincs dekóder a hanghoz: kimondja, nem állít szinkront, és a sáv nem választható", () => {
    const tracks = [{ id: 1, kind: "audio", lang: "hun", codec: "eac3", channels: 6, playable: false }, { id: 2, kind: "audio", codec: "eac3", playable: false }] as VideoStateMessage["tracks"];
    start({ aid: 0, tracks });
    [1, 2, 3, 4].forEach(() => nativeEvent({ token: 7, event: "position", position: 5, playing: true, avsyncMs: 0 }));
    expect(q("video-sync")).toBeNull();
    expect(q("video-no-audio")!.textContent).toBe("A film hang nélkül megy: a hangjához itt nincs dekóder (E-AC-3).");
    click("btn-video-audio");
    expect(q<HTMLButtonElement>("video-audio-1")!.disabled).toBe(true);
    expect(q("video-audio-1")!.textContent).toBe("Magyar 5.1nincs dekóder: E-AC-3");
    click("btn-video-more");
    click("btn-video-details");
    expect(q("video-details")!.textContent).toContain("Hangnincs dekóder: E-AC-3");
    act(() => q("video-no-audio")!.querySelector("button")!.click());
    expect(q("video-no-audio")).toBeNull();
    state({ aid: 2, tracks: [tracks![0]!, { id: 2, kind: "audio", codec: "aac" }] });   // van lejátszható sáv: szól
    expect(q("video-sync")).not.toBeNull();
    state({ aid: 0, tracks: [] });   // eleve néma film: nincs miről szólni
    expect(q("video-no-audio")).toBeNull();
  });

  it("„Kép és hang együtt” csak mérés után, és csak ha igaz; a Részletek a mért értékeket mutatja", () => {
    start({ hwdec: "vaapi", aid: 1 });
    const tick = (avsyncMs: number, dropped = 0) => nativeEvent({ token: 7, event: "position", position: 5, playing: true, avsyncMs, dropped, frame: 120 });
    expect(q("video-sync")).toBeNull();
    [600, 2, 3].forEach((x) => tick(x));
    expect(q("video-sync")).toBeNull();
    [2, 1].forEach((x) => tick(x));
    expect(q("video-sync")!.textContent).toBe("Kép és hang együtt");
    Array.from({ length: 20 }, (_, i) => tick(92, i * 2));
    expect(q("video-sync")!.textContent).toBe("A kép és a hang eltér: 92 ms");
    nativeEvent({ token: 7, event: "loaded", container: "matroska,webm", bytes: 18.4e9 });
    click("btn-video-more");
    click("btn-video-details");
    const text = q("video-details")!.textContent!;
    expect(text).toContain("MATROSKA · 18,4 GB");
    expect(text).toContain("Videokártyával");
    expect(text).toContain("Eldobott képkockák38");
    expect(text).toContain("Úgy tűnik, a gép nem bírja");
    expect(q("video-slow")!.textContent).toContain("Úgy tűnik, a gép nem bírja");
    act(() => q("video-slow")!.querySelector("button")!.click());
    expect(q("video-slow")).toBeNull();
    Array.from({ length: 20 }, () => tick(1, 38));   // helyreállt
    expect(q("video-details")!.textContent).not.toContain("nem bírja");
    act(() => vi.advanceTimersByTime(VIDEO_IDLE_MS + 10));
    expect(q("video-details")).not.toBeNull();   // lejátszás közben is nyitva marad
    click("btn-video-details-close");
    expect(q("video-details")).toBeNull();
  });

  it("billentyűk: tekerés, felirat, pillanatkép; a léptetés csak szünetben", () => {
    start({ sid: 2 });
    act(() => usePlayerStore.setState({ media: { ...usePlayerStore.getState().media, position: 100, duration: 200, playing: false } }));
    sent = [];
    key("ArrowRight");
    expect(sent.at(-1)).toMatchObject({ type: "media", action: "seek", position: 105 });
    key("c");
    expect(sent.at(-1)).toEqual({ type: "video_set", key: "sid", value: -1 });
    key("s");
    expect(sent.at(-1)).toEqual({ type: "video_set", key: "snapshot", value: true });
    nativeEvent({ token: 7, event: "snapshot", ok: true, where: "pictures" });
    expect(sent.at(-1)).toMatchObject({ key: "snapshot" });   // a visszajelzés a lapé
    expect(q("video-toast")!.textContent).toBe("Mentve a Képek mappába");
    const n = sent.length;
    key(".");
    expect(sent.length).toBe(n);
    expect(q("video-step")).toBeNull();
    state({ status: "paused", playing: false });
    nativeEvent({ token: 7, event: "position", position: 5, playing: false, frame: 54743 });
    expect(q("video-frame")!.textContent!.replace(/\s/g, " ")).toBe("54 743. képkocka");
    key(".");
    expect(sent.at(-1)).toEqual({ type: "video_set", key: "step", value: 1 });
  });

  it("„Folytatás innen”: 6 másodpercig látszik, „Elölről” az elejére teker", () => {
    ingest({ type: "video_open", token: 8, path: PATH, start: 2284, paused: false });
    state({ token: 8, resumedAt: 2284 });
    expect(q("video-resume")!.textContent).toContain("Folytatás innen: 38:04");
    sent = [];
    click("btn-video-from-start");
    expect(sent.at(-1)).toMatchObject({ type: "media", action: "seek", position: 0 });
    expect(q("video-resume")).toBeNull();
    ingest({ type: "video_open", token: 9, path: PATH, start: 2284, paused: false });
    state({ token: 9, resumedAt: 2284 });
    act(() => vi.advanceTimersByTime(RESUME_CARD_MS + 10));
    expect(q("video-resume")).toBeNull();
    key("f");
    expect(q("video-resume")).toBeNull();
  });

  it("a kerek lejátszósáv csak a videónézeté", () => {
    const html = document.documentElement;
    expect(html.hasAttribute("data-video-view")).toBe(false);
    start();
    expect(html.hasAttribute("data-video-view")).toBe(true);
    state({ status: "idle", token: 0 });
    expect(html.hasAttribute("data-video-view")).toBe(false);
  });

  it("a sor filmnél „elem”, csak zenénél „szám”", () => {
    const other = document.createElement("div");
    document.body.appendChild(other);
    const r2 = createRoot(other);
    act(() => { usePlayerStore.setState({ queueItems: [{ id: "a", title: "Szám" }] }); r2.render(<QueuePanel />); });
    expect(other.textContent).toContain("1 szám");
    act(() => usePlayerStore.setState({ queueItems: [{ id: "a", title: "Szám" }, { id: "v_1", title: "Film", kind: "video" }] }));
    expect(other.textContent).toContain("2 elem");
    act(() => { r2.unmount(); usePlayerStore.setState({ queueItems: [] }); });
    other.remove();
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
    act(() => r2.render(<><PlayerBar /><QueuePanel /></>));
    await act(async () => { q("player-open")!.click(); await vi.advanceTimersByTimeAsync(50); });
    expect(q("open-film")).toBeNull();
    await act(async () => { q("player-open")!.click(); await vi.advanceTimersByTimeAsync(50); });
    window.aetherPickVideoFile = async () => PATH;
    state({ status: "idle", token: 0 });
    sent = [];
    await menu("open-film");
    expect(sent).toContainEqual({ type: "queue_play", source: "files", paths: [PATH] });
    ingest({ type: "queue_result", ok: false, error: "not_video" });
    expect(q("video-open-error")!.textContent).toContain("nem videó");
    act(() => r2.unmount());
    other.remove();
  });
});
