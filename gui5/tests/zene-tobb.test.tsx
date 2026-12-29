// @vitest-environment jsdom
// Időzítő, megállás, részlet ismétlése és jelölés zene közben (elfogadott rajz: _eszkozok/rajzok-2026-12-29-zene; mezők:
// video-2-kor-mezok-2026-12-29.md). A motor válaszai itt kitaláltak, a video2-l3 ág forrása szerint.
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { PlayerBar } from "@/components/PlayerBar";
import { ActiveExtras, StopSoon } from "@/components/PlayExtras";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useKeysStore } from "@/store/keysStore";
import { usePlayerStore } from "@/store/playerStore";
import { useStreamerStore } from "@/store/streamerStore";
import { useSystemStore } from "@/store/systemStore";
import { useVideoStore } from "@/store/videoStore";
import type { ServerMessage } from "@/ws/protocol";
import * as session from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;
const q = <E extends HTMLElement = HTMLElement>(id: string) => document.querySelector<E>(`[data-testid="${id}"]`);
const click = async (id: string) => {
  await act(async () => { q(id)!.click(); });
};
const key = (k: string, target: EventTarget = document.body, extra: KeyboardEventInit = {}) =>
  act(() => void target.dispatchEvent(new KeyboardEvent("keydown", { key: k, bubbles: true, cancelable: true, ...extra })));
const ALL = ["stop_after", "loop", "marks"];
const TRACKS = [{ id: "z1", title: "Hajnali vonat", duration: 307 }, { id: "z2", title: "Üveghegy", duration: 252 }];
const PLAYER = usePlayerStore.getState(), STREAM = useStreamerStore.getState();
let sent: Array<Record<string, unknown>>;
let host: HTMLDivElement, root: Root;
const real = () => sent.filter((m) => m.type !== "video_list");
const last = () => real().at(-1);
const ingest = (m: Record<string, unknown>) => act(() => useVideoStore.getState().ingestServerMessage(m as unknown as ServerMessage));
const status = (s: Record<string, unknown>) => act(() => useSystemStore.setState({ lastStatus: { type: "status", ...s } as never }));
const play = (o: Record<string, unknown> = {}, index = 0) =>
  act(() => usePlayerStore.setState({ queueItems: TRACKS, queueCount: 2, queueIndex: index, media: { ...PLAYER.media, available: true, app: "Aqulify", title: TRACKS[index]!.title, playing: false, position: 91, duration: 307, can: { play: true, pause: true, previous: true, next: true, seek: true }, ...o } }));
const caps = (...c: string[]) => {
  act(() => useDspStore.setState({ caps: c }));
  ingest({ type: "state", caps: c });
};

beforeAll(() => {
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(fs.readFileSync(path.resolve(__dirname, "../../gui_i18n.js"), "utf8"), sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as typeof window.AQ_I18N;
});
beforeEach(() => {
  localStorage.clear();
  sent = [];
  vi.spyOn(session, "sendEngineMessage").mockImplementation((m) => { sent.push(m as unknown as Record<string, unknown>); return true; });
  act(() => {
    useKeysStore.getState().resetAll();
    useStreamerStore.setState(STREAM, true);
    useDspStore.setState({ caps: [] });
    usePlayerStore.setState({ ...PLAYER, queueItems: [], queueIndex: -1 }, true);
    useVideoStore.getState().onDisconnected();
    useVideoStore.setState({ engine: null, hereToken: 0, marks: null, toast: null });
    useSystemStore.setState({ lastStatus: null as never, toasts: [] });
    useAppStore.setState({ lang: "hu", activeView: "sound", connectionPhase: "connected", activeTargetId: "local" });
  });
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
  act(() => root.render(<><PlayerBar /><ActiveExtras /><StopSoon /></>));
});
afterEach(() => {
  act(() => root.unmount());
  host.remove();
  vi.restoreAllMocks();
});

describe("mikor mi látszik", () => {
  it("régi motorral a sáv a mai: nincs gomb, az idővonal sem kap burkot, R és J nem küld", () => {
    play();
    expect(q("player-extras")).toBeNull();
    expect(q("music-timeline")).toBeNull();
    key("r");
    key("j");
    expect(real()).toEqual([]);
  });

  it("csend, más program és UPnP mellett nincs gomb; rádiónál csak a megállás; hálózati lejátszónál nincs ismétlés", async () => {
    caps(...ALL);
    expect(q("player-extras")).toBeNull();
    for (const app of ["Spotify", "UPnP"]) {
      play({ app });
      expect(q("player-extras"), app).toBeNull();
    }
    play({ live: true, duration: 0 });
    await click("player-extras");
    expect(q("btn-px-time-15")).not.toBeNull();
    for (const id of ["btn-px-loop", "btn-px-mark", "btn-px-marks"]) expect(q(id), id).toBeNull();
    act(() => useStreamerStore.setState({ target: { ...STREAM.target, id: "s1", name: "Nappali" } }));
    play();
    expect(q("btn-px-loop")).toBeNull();
    expect(q("btn-px-mark")).not.toBeNull();
  });

  it("a film lapján a sáv gombja nem ismétlődik; más lapon film közben is ott van, a film szavaival", async () => {
    caps(...ALL);
    ingest({ type: "video_state", host: true, ready: true, token: 7, id: "v1", status: "playing", playing: true, title: "Film", duration: 6000 });
    play({ duration: 6000 });
    act(() => useAppStore.setState({ activeView: "cover" }));
    expect(q("player-extras")).toBeNull();
    status({ stopAfter: { mode: "time", left: 40 } });
    expect(q("px-soon")).toBeNull();
    act(() => useAppStore.setState({ activeView: "library" }));
    await click("player-extras");
    expect(q("px-menu")!.textContent).toContain("Megállás a film végén");
    expect(q("px-soon")).not.toBeNull();
  });
});

describe("megállás", () => {
  it("percek, köztük a Ki; a gomb a hátralévő időt mutatja, és a menüből is kikapcsolható", async () => {
    caps("stop_after");
    play();
    await click("player-extras");
    expect([...document.querySelectorAll(".aq-px-times button")].map((b) => b.textContent)).toEqual(["Ki", "15 p", "30 p", "45 p", "60 p", "90 p"]);
    expect(q("btn-px-time-0")!.getAttribute("aria-checked")).toBe("true");
    await click("btn-px-time-0");
    expect(real()).toEqual([]);
    await click("btn-px-time-45");
    expect(last()).toEqual({ type: "stop_after", mode: "time", minutes: 45 });
    expect(q("player-extras")!.textContent).toBe("");   // csak a visszajelzés után
    status({ stopAfter: { mode: "time", left: 2510 } });
    expect(q("player-extras")!.textContent).toBe("42 p");
    expect(q("px-left")!.textContent).toBe("még 42 perc");
    expect(q("btn-px-time-45")!.getAttribute("aria-checked")).toBe("true");
    expect(q("px-active-stop")!.textContent).toBe("Megáll 42 perc múlva");
    await click("btn-px-time-0");
    expect(last()).toEqual({ type: "stop_after", mode: "off" });
    status({ stopAfter: { mode: "time", left: 2510 } });
    await click("btn-px-stop-off");
    expect(last()).toEqual({ type: "stop_after", mode: "off" });
    if (!q("px-menu")) await click("player-extras");   // a menün kívüli kattintás becsukta
    await click("px-stop-end");
    expect(last()).toEqual({ type: "stop_after", mode: "item" });
    status({ stopAfter: { mode: "item" } });
    expect(q("px-active-stop")!.textContent).toBe("Megállás a szám végén");
    expect(q<HTMLInputElement>("px-stop-end")!.checked).toBe(true);
    await click("px-stop-end");
    expect(last()).toEqual({ type: "stop_after", mode: "off" });
  });

  it("rádiónál nincs „a szám végén”, csak időzítő; ami zenénél be volt kapcsolva, az a rádió indulásakor egyszer kikapcsol", async () => {
    caps("stop_after");
    play();
    status({ stopAfter: { mode: "item" } });
    expect(real()).toEqual([]);
    play({ live: true, duration: 0 });
    status({ stopAfter: { mode: "item" } });
    expect(real()).toEqual([{ type: "stop_after", mode: "off" }]);
    status({});
    await click("player-extras");
    expect(q("px-stop-end")).toBeNull();
    await click("btn-px-time-15");
    status({ stopAfter: { mode: "time", left: 900 } });
    expect(real().slice(1)).toEqual([{ type: "stop_after", mode: "time", minutes: 15 }]);   // az időzítő rádiónál is marad
  });

  it("egy perccel előtte bármelyik lapon szól, és kitolható", async () => {
    caps("stop_after");
    play();
    status({ stopAfter: { mode: "time", left: 61 } });
    expect(q("px-soon")).toBeNull();
    status({ stopAfter: { mode: "time", left: 60 } });
    expect(q("px-soon")!.textContent).toBe("1 perc múlva megállMég 15 perc");
    await click("btn-px-soon-more");
    expect(last()).toEqual({ type: "stop_after", mode: "time", minutes: 16 });
  });
});

describe("részlet ismétlése és jelölés", () => {
  it("R zenénél is kezdet, vég, befejezés; szövegmezőben és nyitott párbeszéd mögött nem; a menü sora a következő lépést írja", async () => {
    caps(...ALL);
    play();
    key("r");
    expect(last()).toEqual({ type: "loop_set", a: 91 });
    status({ loop: { a: 91 } });
    await click("player-extras");
    expect(q("btn-px-loop")!.textContent).toBe("Részlet ismétlése: EddigR");
    expect(q("video-loop-a")).not.toBeNull();
    expect(q("px-active-loop")!.textContent).toBe("Ismétlés innen: 1:31Eddig");
    await act(async () => { q("player-extras")!.click(); });
    play({ position: 152 });
    await click("btn-px-loop-end");
    expect(last()).toEqual({ type: "loop_set", a: 91, b: 152 });
    status({ loop: { a: 91, b: 152 } });
    expect(q("px-active-loop")!.textContent).toBe("Ismétlés: 1:31 – 2:32");
    await click("btn-px-loop-off");
    expect(last()).toEqual({ type: "loop_set", a: -1 });
    const n = real().length;
    const input = document.createElement("input"), dlg = document.createElement("div");
    host.append(input);
    key("r", input);
    dlg.setAttribute("role", "dialog");
    document.body.append(dlg);
    key("j");
    dlg.remove();
    expect(real().length).toBe(n);
  });

  it("a szám jelöléseit váltáskor kéri; J jelöl és visszajelez; a listában ugrás, átnevezés, törlés", async () => {
    caps(...ALL);
    play();
    expect(real()).toEqual([{ type: "marks_get", id: "z1" }]);
    ingest({ type: "marks", id: "z1", items: [{ n: 1, t: 48, title: "Belép a bőgő" }] });
    expect(document.querySelectorAll('[data-testid="video-mark-sign"]').length).toBe(1);
    key("j");
    expect(last()).toEqual({ type: "mark_add", id: "z1", t: 91, title: "" });
    ingest({ type: "marks", id: "z1", items: [{ n: 1, t: 48, title: "Belép a bőgő" }, { n: 2, t: 91, title: "" }] });
    expect(useSystemStore.getState().toasts.map((x) => x.text)).toEqual(["Jelölés hozzáadva"]);
    const seekTo = vi.fn();
    act(() => usePlayerStore.setState({ seekTo }));
    await click("player-extras");
    await click("btn-px-marks");
    expect([...document.querySelectorAll(".aq-px-marks li")].map((e) => e.textContent)).toEqual(["Belép a bőgő0:48", "2. jelölés1:31"]);
    expect(document.querySelector(".aq-px-marks img, .aq-px-marks i")).toBeNull();
    await click("btn-video-mark-1");
    expect(seekTo).toHaveBeenCalledWith(48);
    await click("btn-video-mark-rename-2");
    const input = q<HTMLInputElement>("video-mark-name-2")!;
    key("Escape", input);
    expect(q("video-mark-name-2")).toBeNull();
    expect(q("px-menu")).not.toBeNull();
    await click("btn-video-mark-remove-2");
    expect(last()).toEqual({ type: "mark_remove", id: "z1", n: 2 });
    await click("btn-px-back");
    expect(q("btn-px-marks")!.textContent).toContain("2");
    // következő szám: az előzőé eltűnik, az újé kérés után jön; a régi szám késő válasza nem számít
    play({ title: "Üveghegy", duration: 252 }, 1);
    expect(last()).toEqual({ type: "marks_get", id: "z2" });
    ingest({ type: "marks", id: "z1", items: [{ n: 1, t: 48, title: "" }] });
    expect(useVideoStore.getState().marks).toBeNull();
  });

  it("ha a motor nem menti a jelölést, azt kiírja", () => {
    caps(...ALL);
    play();
    key("j");
    ingest({ type: "marks", id: "z1", items: [], error: "unknown" });
    expect(useSystemStore.getState().toasts.map((x) => [x.kind, x.text])).toEqual([["error", "A jelölést nem sikerült menteni."]]);
  });
});
