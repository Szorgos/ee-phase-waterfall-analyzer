// Filmek a Zenetár mappáiban: darabszám, kis kép, indítás; film nélküli motornál a mappanézet a régi.
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { bindNativeVideo, useVideoStore } from "@/store/videoStore";
import { FILMS_PAGE } from "@/views/library/FolderFilms";
import { FoldersPane } from "@/views/library/FoldersPane";
import type { ServerMessage } from "@/ws/protocol";
import { filmLeftText } from "@/utils/filmLeft";
import * as session from "@/ws/session";

(globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;
const player0 = usePlayerStore.getState();
let host: HTMLElement, root: Root, sent: Array<Record<string, unknown>>, native: Array<Record<string, unknown>>, unbind: () => void;
const all = (s: string) => [...host.querySelectorAll<HTMLElement>(s)];
const text = (s: string) => all(s).map((e) => e.textContent);
const film = (id: string, x = {}) => ({ id, title: id, duration: 0, position: 0, ...x });
const track = (id: string) => ({ id, title: id, duration: 100 });
const answer = (m: Record<string, unknown>) => act(() => {
  usePlayerStore.getState().ingestServerMessage(m as unknown as ServerMessage);
  useVideoStore.getState().ingestServerMessage(m as unknown as ServerMessage);
});
const folder = (m: Record<string, unknown>) => answer({ type: "library_folder", id: "f1", name: "Koncertek", folders: [], tracks: [], ...m });
const button = (label: string) => all(".aq-zt-album-gombok button").find((b) => b.textContent === label)!;

beforeAll(() => {
  const sandbox: { window: Record<string, unknown> } = { window: {} };
  vm.runInNewContext(fs.readFileSync(path.resolve(__dirname, "../../gui_i18n.js"), "utf8"), sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as typeof window.AQ_I18N;
});
beforeEach(async () => {
  vi.useFakeTimers();
  sent = [];
  native = [];
  vi.spyOn(session, "sendEngineMessage").mockImplementation((m) => { sent.push(m as unknown as Record<string, unknown>); return true; });
  window.aqVideoNative = vi.fn(async (r: Record<string, unknown>) => { native.push(r); return r.op === "init" ? { ready: true, mpv: "", decoders: [], screens: [] } : null; });
  usePlayerStore.setState(player0, true);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeTargetId: "local" });
  useVideoStore.setState({ engine: null, posters: {}, recent: [] });
  unbind = bindNativeVideo();
  await act(async () => { useVideoStore.getState().onConnected(); await vi.advanceTimersByTimeAsync(10); });   // az ablak bejelentkezett
  sent = [];
  native = [];
  act(() => usePlayerStore.setState((x) => ({ media: { ...x.media, playing: false } })));
  host = document.body.appendChild(document.createElement("div"));
  root = createRoot(host);
  act(() => root.render(<FoldersPane />));
});
afterEach(() => {
  act(() => { vi.runOnlyPendingTimers(); });   // a gyűjtött képkérés időzítője ne maradjon a következő tesztre
  act(() => root.unmount());
  unbind();
  host.remove();
  delete window.aqVideoNative;
  vi.useRealTimers();
  vi.restoreAllMocks();
});

describe("filmek a Zenetár mappáiban", () => {
  it("a csempén szám és film; csak filmes mappán nincs „0 szám”; a menü mindegyiken ott van", () => {
    expect(sent).toContainEqual({ type: "library_folder", id: "", videos: true });
    folder({ id: "", name: "", folders: [
      { id: "a", name: "A", tracks: 248, videos: 0 }, { id: "b", name: "B", tracks: 12, videos: 8 },
      { id: "c", name: "C", tracks: 0, videos: 6, videoIds: ["v_1", "v_2", "v_3"] }, { id: "d", name: "D", tracks: 0, videos: 0 }] });
    expect(text(".aq-zt-mdb")).toEqual(["248 szám", "12 szám8 film", "6 film", "0 szám"]);
    expect(all(".aq-zt-mcsempe").map((e) => [e.querySelectorAll('[data-testid="video-thumb"]').length, e.querySelector(".aq-zt-mcsempe-menu") !== null]))
      .toEqual([[0, true], [0, true], [3, true], [0, true]]);
  });

  it("a megnyitott mappában felül a filmek, a hossz vagy a hátralévő idő; kattintásra az az egy film indul", () => {
    folder({ videos: [film("v_a", { duration: 7641, position: 3801 }), film("v_b", { duration: 5885 }), film("v_c")], tracks: [track("t1")] });
    expect(text(".aq-zt-resz")).toEqual(["Filmek 3 film", "Számok 1 szám"]);
    expect(text(".aq-zt-film > small")).toEqual(["Hátravan 1 óra 4 perc", "1:38:05", ""]);
    // egész óránál nincs „0 perc”, egy óra alatt csak perc; más nyelven is
    expect([filmLeftText("hu", 5420, 1840), filmLeftText("hu", 7200, 0), filmLeftText("hu", 100, 90), filmLeftText("de", 3600, 0), filmLeftText("ja", 3660, 0)])
      .toEqual(["Hátravan 1 óra", "Hátravan 2 óra", "Hátravan 1 perc", "Noch 1 Std.", "残り 1 時間 1 分"]);
    expect(text('[data-testid="folder-counts"]')).toEqual(["1 szám · 3 film"]);
    sent = [];
    act(() => all(".aq-zt-film")[1]!.click());
    expect(sent.at(-1)).toEqual({ type: "queue_play", source: "videos", ids: ["v_b"] });
    act(() => button("Lejátszás").click());
    expect(sent.at(-1)).toEqual({ type: "queue_play", source: "folder", id: "f1" });
  });

  it("csak filmes mappában a Lejátszás a filmeké, legfeljebb ezer; a kártyák adagokban épülnek", () => {
    vi.stubGlobal("IntersectionObserver", class { observe() {} disconnect() {} });
    folder({ videos: Array.from({ length: 1200 }, (_, i) => film(`v_${i}`)) });
    expect(all(".aq-zt-film")).toHaveLength(FILMS_PAGE);
    vi.unstubAllGlobals();
    act(() => button("Keverve").click());
    const last = sent.at(-1) as { source: string; ids: string[] };
    expect([last.source, last.ids.length, last.ids[0]]).toEqual(["videos", 1000, "v_0"]);
    expect(sent.at(-2)).toEqual({ type: "queue_shuffle", on: true });
  });

  it("kis kép: egy kérés a látható filmekre, de csak a bejelentkezés után; az útvonal csak az ablakhoz megy, a tárolóba nem", async () => {
    useVideoStore.getState().onDisconnected();
    folder({ videos: [film("v_p1"), film("v_p2")] });
    act(() => vi.advanceTimersByTime(100));
    expect(sent.filter((m) => m.type === "video_paths")).toEqual([]);
    await act(async () => { useVideoStore.getState().onConnected(); await vi.advanceTimersByTimeAsync(100); });
    expect(sent.map((m) => m.type).filter((x) => /^video_/.test(String(x)))).toEqual(["video_host", "video_paths"]);
    native = [];
    expect(sent.filter((m) => m.type === "video_paths")).toEqual([{ type: "video_paths", ids: ["v_p1", "v_p2"] }]);
    answer({ type: "video_paths", items: [{ id: "v_p1", path: "/titkos/a.mkv" }] });
    await act(async () => { await vi.advanceTimersByTimeAsync(10); });
    expect(native).toEqual([{ op: "learn", paths: ["/titkos/a.mkv"] }, { op: "poster", ids: ["v_p1"] }]);
    act(() => (window as unknown as { aqVideoEvent: (e: unknown) => void }).aqVideoEvent({ event: "poster", id: "v_p1", src: "data:image/jpeg;base64,AAAA" }));
    expect(all(".aq-zt-film").map((e) => e.querySelector("img") !== null)).toEqual([true, false]);
    expect(JSON.stringify([useVideoStore.getState(), usePlayerStore.getState()])).not.toContain("titkos");
  });

  it("nagy mappa: csak a látszó filmek képe készül, egyszerre kettő, zene közben egy; film alatt szünetel", async () => {
    const seen = new Map<Element, (on: boolean) => void>();
    vi.stubGlobal("IntersectionObserver", class {
      cb: (es: unknown[]) => void;
      constructor(cb: (es: unknown[]) => void) { this.cb = cb; }
      observe(el: Element) { seen.set(el, (on) => this.cb([{ isIntersecting: on }])); }
      disconnect() {}
    });
    const see = (from: number, to: number, on: boolean) => act(() => { all(".aq-zt-film .aq-vid-thumb").slice(from, to).forEach((e) => seen.get(e)!(on)); });
    const wait = (ms = 100) => act(async () => { await vi.advanceTimersByTimeAsync(ms); });
    const ids = (from: number, to: number) => Array.from({ length: to - from }, (_, i) => `v_n${from + i}`);
    const asks = () => sent.filter((m) => m.type === "video_paths").flatMap((m) => m.ids as string[]);
    const paths = (list: string[]) => answer({ type: "video_paths", items: list.map((id) => ({ id, path: `/f/${id}.mkv` })) });
    const posters = () => native.filter((n) => n.op === "poster").flatMap((n) => n.ids as string[]);
    const done = (id: string, src = "data:image/jpeg;base64,AAAA") => act(() => (window as unknown as { aqVideoEvent: (e: unknown) => void }).aqVideoEvent({ event: "poster", id, src }));

    folder({ videos: ids(0, 400).map((id) => film(id)) });
    await wait();
    expect(asks()).toEqual([]);
    see(0, 10, true);
    await wait();
    expect(asks()).toEqual(ids(0, 10));
    paths(ids(0, 10));
    await wait();
    expect(posters()).toEqual(ids(0, 2));
    // továbbgörgetve a kigördültek kiesnek, az újak következnek
    see(0, 10, false);
    see(20, 30, true);
    await wait();
    see(20, 30, false);
    see(50, 60, true);
    await wait();
    paths(ids(20, 30));   // a korábbi kérés válasza a közben láthatóvá vált filmeket nem ejti ki
    await wait();
    expect(asks().slice(-10)).toEqual(ids(50, 60));
    paths(ids(50, 60));
    await wait();
    done("v_n0");
    done("v_n1", "");
    expect(posters()).toEqual([...ids(0, 2), ...ids(50, 52)]);
    // zene közben egyszerre egy
    act(() => usePlayerStore.setState((x) => ({ media: { ...x.media, playing: true } })));
    done("v_n50");
    expect(posters()).toHaveLength(4);
    done("v_n51");
    expect(posters().slice(4)).toEqual(["v_n52"]);
    // film alatt nem indul új; a végén folytatódik
    answer({ type: "video_state", status: "playing", token: 5 });
    done("v_n52");
    await wait(1000);
    expect(posters()).toHaveLength(5);
    answer({ type: "video_state", status: "idle", token: 0 });
    expect(posters().slice(5)).toEqual(["v_n53"]);
    // válasz nélkül sem akad el
    await wait(21_000);
    expect(posters().at(-1)).toBe("v_n54");
    // a kép nélkül maradt film újra látszva ismét sorra kerül
    see(50, 60, false);
    see(1, 2, true);
    await wait();
    expect(asks().at(-1)).toBe("v_n1");
    vi.unstubAllGlobals();
  });

  it("böngészőben és távoli gépnél nem kér útvonalat", () => {
    useAppStore.setState({ activeTargetId: "masik" });
    folder({ videos: [film("v_x1")] });
    act(() => vi.advanceTimersByTime(100));
    useAppStore.setState({ activeTargetId: "local" });
    delete window.aqVideoNative;
    folder({ videos: [film("v_x2")] });
    act(() => vi.advanceTimersByTime(100));
    expect(sent.some((m) => m.type === "video_paths")).toBe(false);
  });

  it("új bejárás és a film vége után a nyitott mappa frissül", () => {
    act(() => usePlayerStore.getState().openFolder("f1", "Koncertek"));
    folder({ videos: [film("v_a")] });
    const asks = () => sent.filter((m) => m.type === "library_folder" && m.id === "f1").length;
    const n = asks();
    act(() => usePlayerStore.setState((s) => ({ libraryInfo: { ...s.libraryInfo, rev: s.libraryInfo.rev + 1 } })));
    expect(asks()).toBe(n + 1);
    answer({ type: "video_state", status: "playing", token: 3 });
    expect(asks()).toBe(n + 1);
    answer({ type: "video_state", status: "idle", token: 0 });
    expect(asks()).toBe(n + 2);
    // film közben a Most szól lap van elöl: a Zenetárba visszatérve is friss a félbehagyott hely
    act(() => root.render(null));
    act(() => root.render(<FoldersPane />));
    expect(asks()).toBe(n + 3);
  });

  it("filmet nem adó motornál a nézet a régi", () => {
    folder({ folders: [{ id: "a", name: "A", tracks: 3 }], tracks: [track("t1")] });
    expect(text(".aq-zt-mdb")).toEqual(["3 szám"]);
    expect([all(".aq-zt-film").length, all(".aq-zt-resz").length, all('[data-testid="folder-counts"]').length]).toEqual([0, 0, 0]);
  });
});
