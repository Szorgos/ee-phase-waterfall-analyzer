// A cikkből a felületre vivő gomb és a hibakereső cikkek élő sorai.
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { EXCESS_COMMON_CAP } from "@/dsp/excessCommon";
import { helpArticles } from "@/help/articles";
import { HelpDialog } from "@/help/HelpDialog";
import { openHelp } from "@/help/helpStore";
import { liveHelpLines, type LiveHelpState } from "@/help/liveStatus";
import { goToPlace, HELP_PLACES, helpPlace, placeLabel, type PlaceState } from "@/help/places";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { useStreamerStore } from "@/store/streamerStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { MEASURE_PAGES, useMeasureStore } from "@/views/measure/measureStore";
import { buildSettingsViewSlots } from "@/views/SettingsView";
import * as wsSession from "@/ws/session";
import type { EngineStatusMessage } from "@/ws/protocol";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const q = (id: string) => document.querySelector<HTMLElement>(`[data-testid="${id}"]`);
const ALL: PlaceState = { connected: true, caps: ["multiout", EXCESS_COMMON_CAP], hasMultiout: true, hasQuality: true };

beforeAll(() => {
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(fs.readFileSync(path.resolve(process.cwd(), "..", "gui_i18n.js"), "utf8"), sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
});

beforeEach(() => {
  localStorage.clear();
  useAppStore.setState({
    connectionPhase: "connected",
    lang: "hu",
    activeTargetId: "local",
    activeView: "sound",
    toolsPage: "cards",
    masterBypass: false,
  });
  useSystemStore.setState({ activeModal: null, lastStatus: null });
  useStreamerStore.setState({ target: null });
  useDspStore.setState({ quality: null, multiout: null, caps: [] });
});
afterEach(() => vi.restoreAllMocks());

describe("a cikk helye", () => {
  it("minden hely létező cikkhez tartozik, és mindkét nyelven valódi felirata van", () => {
    const ids = helpArticles("hu").map((a) => a.id);
    for (const [id, place] of Object.entries(HELP_PLACES)) {
      expect(ids).toContain(id);
      // A le nem fordított kulcs pontot tartalmazna („mod.eq”)
      for (const l of ["hu", "en"] as const) expect(placeLabel(place, l), id).not.toMatch(/\b[a-z0-9]+\.[a-z]/i);
    }
    expect(placeLabel(HELP_PLACES["nem-szol-semmi"]!, "hu")).toBe("Beállítások › Eszköz");
    expect(placeLabel(HELP_PLACES["szobarajz"]!, "hu")).toBe("Mérés › Szobarajz");
  });

  it("nincs gomb, ahol a hely nem egyértelmű vagy most nem érhető el", () => {
    expect(helpPlace("szojegyzek", ALL)).toBeNull();
    expect(helpPlace("toString", ALL)).toBeNull();
    expect(helpPlace("tobb-kimenet-keresztvalto", ALL)).not.toBeNull();
    expect(helpPlace("tobb-kimenet-keresztvalto", { ...ALL, hasMultiout: false })).toBeNull();
    expect(helpPlace("fazissimitas", ALL)).not.toBeNull();
    expect(helpPlace("fazissimitas", { ...ALL, caps: [] })).toBeNull();
    expect(helpPlace("burn-in", ALL)).not.toBeNull();
    expect(helpPlace("burn-in", { ...ALL, connected: false })).toBeNull();
    expect(helpPlace("video-kesik", { ...ALL, hasQuality: false })).toBeNull();
    // Motor nélkül is odatalál a beállításokhoz: épp akkor kell
    expect(helpPlace("nem-szol-semmi", { ...ALL, connected: false })).not.toBeNull();
  });

  it("minden hely megnyílik, és közben sem beállítást, sem mérést, sem lejátszást nem küld a motornak", () => {
    const send = vi.spyOn(wsSession, "sendEngineMessage").mockReturnValue(true as never);
    for (const place of Object.values(HELP_PLACES)) {
      useSystemStore.setState({ activeModal: "help" });
      useAppStore.setState({ activeView: place.at === "cover" ? "sound" : "cover", toolsPage: "cards", inspectorOpen: false });
      usePlayerStore.setState({ queuePanelInSound: true });
      goToPlace(place);
      const app = useAppStore.getState();
      const dsp = useDspStore.getState();
      expect(useSystemStore.getState().activeModal).toBe(place.at === "tool" ? place.id : null);
      if (place.at === "module") {
        expect([app.activeView, dsp.selectedModule, dsp.moduleParamsOpen, dsp.stageMode]).toEqual(["sound", place.id, true, "curve"]);
        expect(usePlayerStore.getState().queuePanelInSound).toBe(false);
      } else if (place.at === "stage") expect([app.activeView, dsp.stageMode]).toEqual(["sound", place.id]);
      else if (place.at === "library") expect([app.activeView, usePlayerStore.getState().libTab]).toEqual(["library", place.id]);
      else if (place.at === "measure") {
        // Oldal nélkül megadott hely: a lecsengés nézetei. Amint van külön oldaluk, oda kell nyílniuk, addig az Elemzésre
        const decayPage = MEASURE_PAGES.find((p) => !["result", "analysis", "plan"].includes(p)) ?? "analysis";
        expect([app.activeView, app.toolsPage, useMeasureStore.getState().page]).toEqual(["tools", "measure", place.id ?? decayPage]);
        if (place.view) expect(useMeasureStore.getState().view).toBe(place.view);
      } else if (place.at === "tool") expect(app.activeView).toBe("tools");
      else if (place.at === "compare") expect([app.activeView, app.toolsPage]).toEqual(["tools", "compare"]);
      else expect(app.activeView).toBe(place.at);
    }
    // A zenetár fülei a listájukat kérik le, két ablak pedig a saját állapotát, ahogy kézzel nyitva is; más üzenet nem mehet
    const types = [...new Set(send.mock.calls.map((c) => (c[0] as { type: string }).type))];
    const lists = ["library_albums", "library_folder", "library_browse", "playlist_list", "queue_get", "radio_list", "get_remote", "get_auto_profile_config"];
    expect(types.filter((x) => !lists.includes(x))).toEqual([]);
    expect(useToolsStore.getState().room.sweepRunning).toBe(false);
  });
});

const status = (o: Partial<EngineStatusMessage>): EngineStatusMessage => ({ type: "status", ...o });
const st = (o: Partial<LiveHelpState> = {}): LiveHelpState => ({
  phase: "connected",
  remoteTarget: false,
  status: status({}),
  streaming: false,
  bypass: false,
  currentSink: "a",
  sinks: [],
  liveMs: undefined,
  ...o,
});
const keys = (id: string, s: LiveHelpState) => liveHelpLines(id, s).map((l) => l.key);
const muted = status({ volume: { muted: true, level: 0.5 } });
const bluetooth = [{ name: "a", kind: "bluetooth" } as never];

describe("élő sorok", () => {
  it("hiányzó vagy ismeretlen értékről nem állít semmit; nem hibakereső cikknél nincs sor", () => {
    for (const id of ["nem-szol-semmi", "torz-vagy-recseg", "video-kesik", "mashogy-szol"]) {
      expect(keys(id, st()), id).toEqual([]);
      expect(keys(id, st({ status: null })), id).toEqual([]);
      expect(keys(id, st({ phase: "connecting", status: muted })), id).toEqual([]);
    }
    expect(keys("nem-szol-semmi", st({ status: status({ problem: "valami új", volume: { level: "0" as never } }) }))).toEqual([]);
    expect(keys("loudness", st({ phase: "disconnected" }))).toEqual([]);
  });

  it("kapcsolat nélkül csak ezt mondja, a régi értékeket nem", () => {
    expect(keys("nem-szol-semmi", st({ phase: "disconnected", status: muted }))).toEqual(["help.now.offline"]);
  });

  it("némítás, nulla hangerő, kizárólagos mód, készenlét", () => {
    expect(keys("nem-szol-semmi", st({ status: muted }))).toEqual(["help.now.muted"]);
    expect(keys("nem-szol-semmi", st({ status: status({ volume: { muted: false, level: 0 } }) }))).toEqual(["help.now.volumeZero"]);
    expect(keys("nem-szol-semmi", st({ status: status({ volume: { muted: false, level: 0.4 } }) }))).toEqual([]);
    // A bekapcsolt, de most nem élő kizárólagos mód nem ok
    expect(keys("nem-szol-semmi", st({ status: status({ path: { exclusive: { active: false } } }) }))).toEqual([]);
    expect(keys("nem-szol-semmi", st({ status: status({ path: { exclusive: { active: true } }, dspState: "idle" }) }))).toEqual([
      "help.now.exclusive",
      "help.now.idle",
    ]);
  });

  it("hálózati lejátszónál a gép saját némítása, késése és Bluetooth-kimenete nem számít", () => {
    const s = st({ streaming: true, sinks: bluetooth, status: muted, liveMs: 40 });
    expect(keys("nem-szol-semmi", s)).toEqual(["help.now.streaming"]);
    expect(keys("video-kesik", s)).toEqual(["help.now.streaming"]);
  });

  it("akadozás, Limiter, késés és Bluetooth", () => {
    const la = (o: object) => status({ loadAdvisor: { v: 2, ...o } as never });
    expect(keys("torz-vagy-recseg", st({ status: la({ phase: "overload" }) }))).toEqual(["help.now.overload"]);
    expect(keys("torz-vagy-recseg", st({ status: la({ phase: "watch", sustained: true, where: "io" }) }))).toEqual(["la2.ioText"]);
    expect(keys("torz-vagy-recseg", st({ status: la({ phase: "ok" }) }))).toEqual([]);
    expect(liveHelpLines("torz-vagy-recseg", st({ status: status({ gr: -3.4 }) }))).toEqual([{ key: "help.now.limiter", vars: { db: 3 } }]);
    expect(keys("torz-vagy-recseg", st({ status: status({ gr: -0.3 }) }))).toEqual([]);
    expect(liveHelpLines("video-kesik", st({ liveMs: 85.3 }))).toEqual([{ key: "help.now.liveMs", vars: { ms: 85 } }]);
    expect(keys("video-kesik", st({ sinks: bluetooth }))).toEqual(["help.now.bluetooth"]);
    expect(keys("mashogy-szol", st({ bypass: true }))).toEqual(["help.now.bypass"]);
  });

  it("távoli gépnél megmondja, hogy a jelzés arra vonatkozik; magában nem áll ott", () => {
    expect(keys("nem-szol-semmi", st({ remoteTarget: true }))).toEqual([]);
    expect(keys("nem-szol-semmi", st({ remoteTarget: true, status: muted }))).toEqual(["help.now.remote", "help.now.muted"]);
  });
});

describe("a Súgó ablakában", () => {
  let container: HTMLDivElement;
  let root: Root;
  beforeEach(() => {
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
  });
  afterEach(() => {
    act(() => root.unmount());
    container.remove();
  });

  it("a némítás sora megjelenik, és a némítás megszűntével eltűnik", () => {
    act(() => root.render(<HelpDialog />));
    act(() => openHelp("nem-szol-semmi"));
    expect(q("help-now")).toBeNull();
    act(() => useSystemStore.setState({ lastStatus: muted }));
    expect(q("help-now")!.querySelector("h3")!.textContent).toBe("A program most ezt jelzi");
    expect(q("help-now")!.querySelector("li")!.textContent).toBe("A kimenet némítva van.");
    act(() => useSystemStore.setState({ lastStatus: status({ volume: { muted: false, level: 0.5 } }) }));
    expect(q("help-now")).toBeNull();
    act(() => openHelp("szojegyzek"));
    expect(q("help-article")).not.toBeNull();
    expect(q("help-open-place")).toBeNull();
  });

  it("a gomb bezárja a Súgót, a nyitott Beállításokat is a jó fülre váltja, és a korábbi ablak nem jön vissza", async () => {
    act(() => useSystemStore.setState({ activeModal: "roomCorrection" }));
    act(() => root.render(<>{buildSettingsViewSlots().stage}<HelpDialog /></>));
    act(() => openHelp("dsd"));
    const btn = q("help-open-place")!;
    expect(btn.textContent).toBe("Megnyitás: Beállítások › Lejátszó");
    await act(async () => void btn.click());
    expect(useSystemStore.getState().activeModal).toBeNull();
    expect(useAppStore.getState().activeView).toBe("settings");
    expect(q("help-link-settings.player")).not.toBeNull();
    // Kézzel elváltva a kérés nem ugrik vissza
    await act(async () => void document.querySelectorAll<HTMLElement>('[role="tab"]')[0]!.click());
    expect(q("help-link-settings.device")).not.toBeNull();
  });
});
