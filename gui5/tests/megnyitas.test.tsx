// „Megnyitás” az alsó sávon és az üres Most szól lapon: csak az látszik, ami ebben az ablakban működik.
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { PlayerBar } from "@/components/PlayerBar";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";
import { bindNativeVideo, useVideoStore } from "@/store/videoStore";
import { buildNowPlayingViewSlots, EMPTY_AFTER_MS } from "@/views/NowPlayingView";
import type { ServerMessage, VideoStateMessage } from "@/ws/protocol";
import * as session from "@/ws/session";

(globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;
const IDLE = { type: "video_state", status: "idle", token: 0 } as VideoStateMessage;
const film = (id: string, x = {}) => ({ id, title: id, duration: 6000, position: 0, available: true, ...x });
const player0 = usePlayerStore.getState(), system0 = useSystemStore.getState();
let host: HTMLElement, root: Root, sent: unknown[];
const q = (id: string) => document.querySelector<HTMLElement>(`[data-testid="${id}"]`);
const wait = (ms = 50) => act(async () => { await vi.advanceTimersByTimeAsync(ms); });
const click = async (id: string) => { act(() => q(id)!.click()); await wait(); };
const items = () => [...document.querySelectorAll<HTMLElement>('[role="menuitem"]')].map((e) => e.dataset.testid);
const show = (el: React.ReactNode) => act(() => root.render(el));
const stage = () => buildNowPlayingViewSlots().stage;
const media = (available: boolean) => act(() => usePlayerStore.setState({ media: { ...usePlayerStore.getState().media, available, title: available ? "Dal" : "" } }));

beforeAll(() => {
  const sandbox: { window: Record<string, unknown> } = { window: {} };
  vm.runInNewContext(fs.readFileSync(path.resolve(__dirname, "../../gui_i18n.js"), "utf8"), sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as typeof window.AQ_I18N;
});
beforeEach(() => {
  vi.useFakeTimers();
  sent = [];
  vi.spyOn(session, "sendEngineMessage").mockImplementation((m) => { sent.push(m); return true; });
  usePlayerStore.setState(player0, true);
  useSystemStore.setState(system0, true);
  useAppStore.setState({ lang: "hu", activeView: "sound", connectionPhase: "connected", activeTargetId: "local", inspectorOpen: false });
  useVideoStore.setState({ engine: IDLE, recent: [], openError: "", fullscreen: false, audioDrop: false, dragVideo: false });
  window.aetherPickVideoFile = async () => "/f/a.mkv";
  window.aetherPickAudioFile = async () => "/z/a.flac";
  host = document.body.appendChild(document.createElement("div"));
  root = createRoot(host);
});
afterEach(() => {
  act(() => root.unmount());
  host.remove();
  delete window.aetherPickVideoFile;
  delete window.aetherPickAudioFile;
  vi.useRealTimers();
  vi.restoreAllMocks();
});

describe("Megnyitás menü", () => {
  it("minden pont, a legutóbbi elérhető filmekkel; a film onnan megy tovább, ahol abbamaradt", async () => {
    useVideoStore.setState({ recent: [film("v_a", { position: 2100 }), film("v_nincs", { available: false }), film("v_b"), film("v_c"), film("v_d")] });
    show(<PlayerBar />);
    await click("player-open");
    expect(items()).toEqual(["open-film", "open-music", "open-url", "open-folder", "open-recent", "open-recent", "open-recent"]);
    expect(q("open-recent")!.textContent).toBe("v_a−1:05:00");
    await click("open-recent");
    expect(sent).toContainEqual({ type: "queue_play", source: "videos", ids: ["v_a"] });
  });

  it("zene: a fájl a motorhoz megy; siker után a Most szól lap, hiba után üzenet és marad a lap", async () => {
    show(<PlayerBar />);
    await click("player-open");
    await click("open-music");
    expect(sent).toContainEqual({ type: "player_open", path: "/z/a.flac" });
    const answer = (ok: boolean) => act(() => usePlayerStore.getState().ingestServerMessage({ type: "player_result", ok } as unknown as ServerMessage));
    const toast = vi.fn();
    useSystemStore.setState({ showToast: toast });
    answer(false);
    expect(toast.mock.calls[0]![0]).toBe("Ezt a zenefájlt nem sikerült megnyitni.");
    expect(useAppStore.getState().activeView).toBe("sound");
    answer(true);
    expect(useAppStore.getState().activeView).toBe("cover");
  });

  it("csak az látszik, ami itt működik: videó nélkül zene, böngészőben és távoli gépnél fájl sem", async () => {
    show(<PlayerBar />);
    const seen = async () => { await click("player-open"); const r = items(); await click("player-open"); return r; };
    act(() => useVideoStore.setState({ engine: null }));
    expect(await seen()).toEqual(["open-music", "open-folder"]);
    act(() => useVideoStore.setState({ engine: IDLE }));
    act(() => useAppStore.setState({ activeTargetId: "masik" }));
    expect(await seen()).toEqual(["open-folder"]);
    delete window.aetherPickVideoFile;
    delete window.aetherPickAudioFile;
    act(() => useAppStore.setState({ activeTargetId: "local" }));
    expect(await seen()).toEqual(["open-folder"]);
    await click("player-open");
    await click("open-folder");
    expect(useSystemStore.getState().activeModal).toBe("libraryRoots");
  });

  it("Ctrl+O megnyitja; a webnézet saját fájlmegnyitása párbeszéd fölött sem indul", async () => {
    show(<PlayerBar />);
    const press = async (x: KeyboardEventInit) => {
      const e = new KeyboardEvent("keydown", { key: "o", bubbles: true, cancelable: true, ...x });
      act(() => { window.dispatchEvent(e); });
      await wait();
      return [e.defaultPrevented, q("open-menu") !== null];
    };
    const box = document.body.appendChild(document.createElement("div"));
    box.setAttribute("role", "dialog");
    expect(await press({ ctrlKey: true })).toEqual([true, false]);
    box.remove();
    expect(await press({})).toEqual([false, false]);
    expect(await press({ ctrlKey: true })).toEqual([true, true]);
  });

  it("sikertelen filmnyitás után az ok akkor is látszik, ha a sor panelja csukva volt", () => {
    act(() => useVideoStore.getState().ingestServerMessage({ type: "queue_result", ok: false, error: "file" } as unknown as ServerMessage));
    expect(useAppStore.getState()).toMatchObject({ activeView: "cover", inspectorOpen: true });
  });
});

describe("üres Most szól", () => {
  it("terület, gomb, Zenetár és a félbehagyott film; zene közben a borító van helyette", async () => {
    useVideoStore.setState({ recent: [film("v_a", { position: 2100 })] });
    show(stage());
    expect(q("np-empty")!.dataset.drop).toBe("true");
    expect(q("np-title")!.textContent).toBe("Húzz ide egy filmet");
    expect(q("np-empty")!.querySelector("p")!.textContent).toBe("vagy válassz a Zenetárból");
    expect(q("btn-video-resume-row")!.textContent).toContain("v_a");
    await click("btn-open-stage");
    expect(items()).toContain("open-film");
    await click("btn-empty-library");
    expect(useAppStore.getState().activeView).toBe("library");
    media(true);
    expect([q("np-empty"), q("cover-card") !== null]).toEqual([null, true]);
  });

  it("számváltás pillanatnyi szünetében nem villan fel", async () => {
    media(true);
    show(stage());
    media(false);
    await wait(EMPTY_AFTER_MS - 100);
    expect(q("np-empty")).toBeNull();
    await wait(200);
    expect(q("np-empty")).not.toBeNull();
  });

  it("behúzás: zenét csak akkor ígér, ha az ablak azt is átadja; a fájlok a „Megnyitás ezzel” útján mennek", async () => {
    const unbind = bindNativeVideo();
    const native = (ev: Record<string, unknown>) => act(() => (window as unknown as { aqVideoEvent: (e: unknown) => void }).aqVideoEvent(ev));
    window.aqVideoNative = async (r) => (r.op === "init" ? { ready: true, mpv: "", decoders: [], screens: [], audioDrop: true } : null);
    useVideoStore.setState({ engine: { ...IDLE, host: true, ready: true } });
    show(stage());
    expect(q("np-title")!.textContent).toBe("Húzz ide egy filmet");
    act(() => useVideoStore.getState().onConnected());
    await wait();
    expect(q("np-title")!.textContent).toBe("Húzz ide egy filmet vagy zenét");
    expect(JSON.stringify(sent.find((m) => (m as { type: string }).type === "video_host"))).not.toContain("audioDrop");
    native({ event: "drag", video: false, audio: true });
    expect(useVideoStore.getState().dragVideo).toBe(true);
    const drop = async (...files: Array<[string, string]>) => {
      sent = [];
      native({ event: "drop", files: files.map(([path, kind]) => ({ path, kind })), add: false, refused: files.length === 0 });
      await wait();
      return sent.filter((m) => /^(queue_play|player_open)$/.test((m as { type: string }).type));
    };
    expect(await drop(["/z/1.flac", "music"], ["/z/2.flac", "music"])).toEqual([{ type: "player_open", path: "/z/1.flac" }]);
    expect(await drop(["/f/1.mkv", "video"], ["/z/2.flac", "music"], ["/f/3.mkv", "video"])).toEqual([{ type: "queue_play", source: "files", paths: ["/f/1.mkv", "/f/3.mkv"] }]);
    expect(await drop()).toEqual([]);
    unbind();
    delete window.aqVideoNative;
  });

  it("ahol film nem nyitható, nem ígér behúzást", () => {
    useVideoStore.setState({ engine: null });
    show(stage());
    expect(q("np-empty")!.dataset.drop).toBe("false");
    expect(q("np-title")!.textContent).toBe("Nincs lejátszás");
    expect(q("btn-open-stage")).not.toBeNull();
  });
});
