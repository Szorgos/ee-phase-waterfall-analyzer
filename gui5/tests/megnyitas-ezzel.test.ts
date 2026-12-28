// @vitest-environment jsdom
// „Megnyitás ezzel”: mikor veszi át a lap a fájlokat az ablaktól, és mit kér a motortól. Az ablak és a kapcsolat utánzat.
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { useAppStore } from "@/store/appStore";
import { takeOpenedFiles } from "@/store/openedFiles";
import { useSystemStore } from "@/store/systemStore";
import { useVideoStore } from "@/store/videoStore";
import type { VideoStateMessage } from "@/ws/protocol";
import * as session from "@/ws/session";
import { loadI18nAndRo } from "./measureHarness";

const video = (n: string) => ({ path: `C:\\Filmek\\${n}.mkv`, kind: "video" });
const music = (n: string) => ({ path: `C:\\Zene\\${n}.flac`, kind: "music" });
let sent: Array<Record<string, unknown>>;
const opens = () => sent.filter((m) => /^(queue_play|queue_add|player_open)$/.test(String(m.type)));
const give = (files: unknown[], more: object = {}) => {
  const f = vi.fn(async () => ({ files, add: false, refused: false, ...more }));
  window.aqTakeOpenFiles = f;
  return f;
};
const engine = (over: Partial<VideoStateMessage> | null) =>
  useVideoStore.setState({ engine: over && ({ type: "video_state", host: true, ready: true, token: 0, status: "idle", ...over } as VideoStateMessage) });
const settle = () => vi.advanceTimersByTimeAsync(0);

beforeAll(() => loadI18nAndRo());
beforeEach(() => {
  vi.useFakeTimers();
  sent = [];
  vi.spyOn(session, "sendEngineMessage").mockImplementation((m) => { sent.push(m as unknown as Record<string, unknown>); return true; });
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeTargetId: "local" });
  engine({});
});
afterEach(() => {
  delete window.aqTakeOpenFiles;
  delete window.aqVideoPackageInfo;
  vi.restoreAllMocks();
  vi.useRealTimers();
});

describe("Megnyitás ezzel", () => {
  it("a motor nélkül az ablaknál maradnak; kapcsolódás után átveszi", async () => {
    const take = give([video("a")]);
    useAppStore.setState({ connectionPhase: "connecting" });
    await takeOpenedFiles();
    expect(take).not.toHaveBeenCalled();
    useAppStore.setState({ connectionPhase: "connected" });
    window.aqOpenPending!();
    await settle();
    expect(opens()).toEqual([{ type: "queue_play", source: "files", paths: ["C:\\Filmek\\a.mkv"] }]);
  });

  it("több film a sorba kerül; ami rögtön utánuk jön, a végére", async () => {
    give([video("1"), music("x"), video("2")]);
    await takeOpenedFiles();
    await settle();
    give([video("3")], { add: true });
    await takeOpenedFiles();
    expect(opens()).toEqual([
      { type: "queue_play", source: "files", paths: ["C:\\Filmek\\1.mkv", "C:\\Filmek\\2.mkv"] },
      { type: "queue_add", next: false, source: "files", paths: ["C:\\Filmek\\3.mkv"] },
    ]);
  });

  it("megvárja, amíg az ablak a motornál bejelentkezik és a lejátszó elkészül; a közben érkező a helyére kerül", async () => {
    engine({ host: false, ready: false });
    give([video("1")]);
    await takeOpenedFiles();
    give([video("2")], { add: true });
    await takeOpenedFiles();
    engine({ ready: false });
    await settle();
    expect(opens()).toEqual([]);
    engine({});
    await settle();
    expect(opens()).toEqual([{ type: "queue_play", source: "files", paths: ["C:\\Filmek\\1.mkv", "C:\\Filmek\\2.mkv"] }]);
  });

  it("hiányzó videócsomagnál rögtön kér, hogy a csomaglap megjelenhessen", async () => {
    engine({ ready: false });
    window.aqVideoPackageInfo = vi.fn(async () => ({ state: "missing", file: "x.zip", pageUrl: "https://pelda.hu/x" }));
    give([video("1")]);
    await takeOpenedFiles();
    await settle();
    expect(opens()).toHaveLength(1);
  });

  it("zene a fájlmegnyitáson megy; több zenéből az első", async () => {
    give([music("1"), music("2")]);
    await takeOpenedFiles();
    expect(opens()).toEqual([{ type: "player_open", path: "C:\\Zene\\1.flac" }]);
  });

  it("elutasított fájlnál és másik gépet irányítva megmondja az okot, és nem küld útvonalat", async () => {
    const toast = vi.spyOn(useSystemStore.getState(), "showToast").mockImplementation(() => undefined as never);
    give([], { refused: true });
    await takeOpenedFiles();
    expect(toast.mock.calls[0]![0]).toContain("Ezt a fájlt nem tudjuk megnyitni");
    useAppStore.setState({ activeTargetId: "nappali" });
    give([video("1")]);
    await takeOpenedFiles();
    await settle();
    expect(toast.mock.calls[1]![0]).toContain("másik gépet irányítasz");
    expect(opens()).toEqual([]);
  });
});
