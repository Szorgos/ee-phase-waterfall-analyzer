/**
 * #14 (2026-12-21): az élő korlát kijelzése és üzemmód-választója a gui5-ben.
 *
 * Adat: a valódi motor state.quality-je. A LINUX_AUTO és a LINUX_SHORT liveCap-je az elszigetelt motorból
 * (47893-as port, PipeWire null-nyelővel, hang nélkül) rögzítve: Automatikus induláskor, majd
 * set_live_cap_mode {mode:"short"} után a sync state; hibás módra a motor {type:"error", error:"live_cap_mode"}-ot
 * adott. A macOS- és a Windows-alak a ws_bridge.hpp buildLiveCapJson felismerés nélküli ágából van (detection:false,
 * illetve reason:"unavailable"), mert azok a platformok itt nem futtathatók.
 * A beolvasás a valódi úton megy: dspStore.ingestServerMessage({type:"state", quality}).
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { SoundQualityDialog } from "@/components/dialogs/SoundQualityDialog";
import { useAppStore } from "@/store/appStore";
import { parseQualityState, useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { LoudnessPanel } from "@/views/sound/modules/LoudnessPanel";
import { QualityNote, SoundQualityCard } from "@/views/sound/SoundQualityCard";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

/** A motor state.quality-je szó szerint (Linux, Automatikus, nincs aktív forrás). */
const LINUX_AUTO = {
  tier: "custom",
  undo: false,
  liveCapMs: 30,
  liveCap: { mode: "auto", active: false, reason: "idle", detection: true, sources: [] },
  live: { ms: 0.0, overrides: [], modes: { eq: 0, loudness: 5, mono: 0, subsonic: 0, limiterOversampling: 22 } },
  player: { ms: 0.0, ownChain: false, modes: { eq: 0, loudness: 5, mono: 0, subsonic: 0, limiterOversampling: 22 } },
  notImplemented: ["player_own_chain"],
};
/** set_live_cap_mode short után a motor sync state-jének liveCap-je szó szerint; a többi mező változatlan maradt. */
const LINUX_SHORT = {
  ...LINUX_AUTO,
  liveCap: { mode: "short", active: true, reason: "manual_short", detection: true, sources: [] },
};
/** buildLiveCapJson felismerés nélküli ága (macOS, Automatikus): nem korlátoz. */
const MAC_AUTO = {
  ...LINUX_AUTO,
  liveCap: { mode: "auto", active: false, reason: "no_detection", detection: false, sources: [] },
  notImplemented: ["live_source_detection"],
};
/** Windows: a böngésző szól (a SourceCap::status alakja, test_core testLiveSourceBrowser). */
const WIN_BROWSER = {
  ...LINUX_AUTO,
  live: { ...LINUX_AUTO.live, ms: 7.6 },
  liveCap: {
    mode: "auto", active: true, reason: "browser", detection: true,
    sources: [
      { app: "chrome", name: "chrome", kind: "browser", override: "auto", active: true },
      { app: "spotify", name: "Spotify", kind: "music", override: "auto", active: true },
    ],
  },
};
/** Élő korlát nélküli motor (cb_.liveCap = false): liveCapMs 0, reason "unavailable". */
const WIN = {
  ...LINUX_AUTO,
  liveCapMs: 0,
  liveCap: { mode: "auto", active: false, reason: "unavailable", detection: false, sources: [] },
  notImplemented: ["player_long_filter", "live_cap"],
};
/** Aktív korlát, a limiter és a loudness lejjebb léptetve (Hangminőség M1: overrides + a futó módok). */
const LINUX_CAPPING = {
  ...LINUX_SHORT,
  live: { ms: 28, overrides: ["limiter", "loudness"], modes: { eq: 0, loudness: 0, mono: 0, subsonic: 0, limiterOversampling: 0 } },
};

const ingest = (quality: unknown) =>
  act(() => {
    useDspStore.getState().ingestServerMessage({ type: "state", quality } as never);
  });

describe("#14: élő korlát – kijelzés és választó a motor állapotából", () => {
  let container: HTMLDivElement;
  let root: Root;
  let sent: unknown[];

  beforeAll(() => {
    const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(code, sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  });

  beforeEach(() => {
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    sent = [];
    vi.spyOn(wsSession, "sendEngineMessage").mockImplementation((m: unknown) => {
      sent.push(m);
      return true;
    });
    useAppStore.setState({ connectionPhase: "connected", lang: "hu" });
    useSystemStore.setState({ activeModal: "soundQuality", lastStatus: null });
    useDspStore.setState({ quality: null, liveCapPending: null, liveCapError: false });
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    vi.restoreAllMocks();
  });

  const q = (id: string) => document.querySelector(`[data-testid="${id}"]`) as HTMLElement | null;
  const renderDialog = () => act(() => root.render(<><SoundQualityDialog /><SoundQualityCard /></>));

  it("beolvasás: a motor liveCap-je; ismeretlen mód vagy ok esetén nincs liveCap (nem találunk ki értéket)", () => {
    expect(parseQualityState(LINUX_SHORT)?.liveCap).toEqual({
      mode: "short", active: true, reason: "manual_short", detection: true,
    });
    expect(parseQualityState({ ...LINUX_AUTO, liveCap: { ...LINUX_AUTO.liveCap, mode: "fast" } })?.liveCap).toBeUndefined();
    expect(parseQualityState({ ...LINUX_AUTO, liveCap: undefined })?.liveCap).toBeUndefined();
  });

  it("Linux, Automatikus: a kijelölés és az állapotsor a motorból jön; kattintásra pontosan set_live_cap_mode megy ki", () => {
    ingest(LINUX_AUTO);
    renderDialog();
    expect(q("sound-quality-live-cap")).not.toBeNull();
    expect(q("btn-live-cap-auto")?.getAttribute("aria-pressed")).toBe("true");
    expect(q("btn-live-cap-short")?.getAttribute("aria-pressed")).toBe("false");
    expect(q("sound-quality-live-cap-state")?.textContent).toBe(
      "Most nem korlátoz – nincs aktív hangforrás, az előző állapot marad"
    );
    expect(q("sound-quality-video-warn")?.textContent).toContain("az Automatikus mód magától kis késésre vált");
    expect(q("sound-quality-cap-badge")).toBeNull();

    act(() => q("btn-live-cap-short")!.click());
    expect(sent).toEqual([{ type: "set_live_cap_mode", mode: "short" }]);
    // a kijelölés nem vált optimistán: amíg a motor nem válaszol, az Automatikus marad kijelölve, a gombok tiltottak
    expect(q("btn-live-cap-auto")?.getAttribute("aria-pressed")).toBe("true");
    expect((q("btn-live-cap-long") as HTMLButtonElement).disabled).toBe(true);

    // a motor sync state-je (LINUX_SHORT) után vált a kijelölés, és a kártyán megjelenik a „korlátoz” jelzés
    ingest(LINUX_SHORT);
    expect(q("btn-live-cap-short")?.getAttribute("aria-pressed")).toBe("true");
    expect(q("btn-live-cap-auto")?.getAttribute("aria-pressed")).toBe("false");
    expect((q("btn-live-cap-long") as HTMLButtonElement).disabled).toBe(false);
    expect(q("sound-quality-live-cap-state")?.textContent).toBe("Most korlátoz (30 ms) – kézi beállítás");
    expect(q("sound-quality-cap-badge")?.textContent).toContain("korlátoz");
    // Mindig rövid: a korlát hat, videós figyelmeztetés nincs
    expect(q("sound-quality-video-warn")).toBeNull();
  });

  it("Élő út: a kártyán a teljes késés áll, a Részletek ablakban a részei és az, ami nincs benne", () => {
    const text = (id: string) => q(id)?.textContent ?? null;
    const QUALITY = { ...LINUX_AUTO, live: { ...LINUX_AUTO.live, ms: 270.2 } };
    // Windows, „Minden hang” be (a tulajdonos esete, 2026-12-28): lánc + híd + kizárólagos kimenet
    useSystemStore.setState({ lastStatus: { platform: "windows", path: { mixer: true }, liveUpsample: { active: true, latencyMs: 738.9 }, liveOutputMs: 20 } as never });
    ingest(QUALITY);
    renderDialog();
    expect(text("sound-quality-card")).toContain("Élő út: ≈ 1030 ms");
    expect(text("sound-quality-live-ms")).toBe("≈ 1030 ms");
    expect(text("sound-quality-live-modules")).toBe("Modulok≈ 270 ms");
    expect(text("sound-quality-live-bridge")).toBe("Minden hang≈ 740 ms");
    expect(text("sound-quality-live-output")).toBe("Kimenet puffere≈ 20 ms");
    expect(text("sound-quality-live-missing")).toBe("Nincs benne a hangkártya és a Windows saját késése.");
    // „Minden hang” ki: az Equalizer APO útján a kimenet nem ismert, ezért nincs sora
    act(() => useSystemStore.setState({ lastStatus: { platform: "windows", path: { mixer: true }, liveUpsample: { active: false, latencyMs: 0 } } as never }));
    expect(text("sound-quality-live-ms")).toBe("≈ 270 ms");
    expect(q("sound-quality-live-bridge")).toBeNull();
    expect(q("sound-quality-live-output")).toBeNull();
    // Linux: a híd és a rendszer által jelzett kimeneti késés is beleszámít
    act(() => useSystemStore.setState({ lastStatus: { platform: "linux", liveUpsample: { active: true, latencyMs: 105 }, liveOutputMs: 180.4 } as never }));
    expect(text("sound-quality-live-ms")).toBe("≈ 560 ms");
    expect(text("sound-quality-live-missing")).toContain("ha a meghajtója nem jelzi");
  });

  it("Rövid híd: a kártyán a rövid út száma, a Részletekben az oka és a szűrője; elakadásnál az is látszik", () => {
    const status = (over: object) => ({ platform: "windows", liveUpsample: { active: true, latencyMs: 94, ...over }, liveOutputMs: 20 }) as never;
    useSystemStore.setState({ lastStatus: status({ shortPath: true }) });
    ingest(WIN_BROWSER);
    renderDialog();
    expect(q("sound-quality-live-ms")?.textContent).toBe("≈ 120 ms");
    expect(q("sound-quality-live-bridge")?.textContent).toBe("Minden hang≈ 94 ms");
    expect(q("sound-quality-live-bridge-note")?.textContent).toBe(
      "Böngésző szól, ezért most rövid úton megy: a beállított szűrő helyett a libsoxr lineáris fázisú szűrője dolgozik."
    );
    act(() => useSystemStore.setState({ lastStatus: status({ latencyMs: 740, shortFailed: true }) }));
    expect(q("sound-quality-live-bridge-note")?.textContent).toContain("ezen a gépen akadozott");
    act(() => useSystemStore.setState({ lastStatus: status({ latencyMs: 740 }) }));
    expect(q("sound-quality-live-bridge-note")).toBeNull();
  });

  it("Windows, böngésző szól: a kártya kimondja az okot és a teljes késést; a böngésző átírható zenére és vissza", () => {
    useSystemStore.setState({ lastStatus: { platform: "windows", liveUpsample: { active: true, latencyMs: 90 } } as never });
    ingest(WIN_BROWSER);
    renderDialog();
    expect(q("sound-quality-cap-badge")?.textContent).toContain("Böngésző szól: rövid késés");
    expect(q("sound-quality-live-ms")?.textContent).toBe("≈ 98 ms");
    expect(q("sound-quality-card")?.textContent).toContain("98 ms");
    expect(q("sound-quality-live-cap-state")?.textContent).toBe("Most korlátoz (30 ms) – böngésző szól");
    expect(q("sound-quality-video-warn")?.textContent).toContain("Böngészőnél és videólejátszónál");
    expect(q("live-cap-app-spotify")).toBeNull();
    const row = q("live-cap-app-chrome")!;
    expect(row.textContent).toContain("Zenét hallgatok benne");
    act(() => row.querySelector("button")!.click());
    ingest({
      ...WIN_BROWSER,
      liveCap: { ...WIN_BROWSER.liveCap, active: false, reason: "music", sources: [{ ...WIN_BROWSER.liveCap.sources[0], kind: "music", override: "music" }] },
    });
    expect(q("live-cap-app-chrome")?.textContent).toContain("a beállított minőség");
    act(() => q("live-cap-app-chrome")!.querySelector("button")!.click());
    expect(sent).toEqual([
      { type: "set_live_cap_app", app: "chrome", kind: "music" },
      { type: "set_live_cap_app", app: "chrome", kind: "auto" },
    ]);
  });

  it("Windows, kis késésű lánc: a motor nem figyel, a felirat ezt mondja (nem azt, hogy nincs hangforrás)", () => {
    useSystemStore.setState({ lastStatus: { platform: "windows" } as never });
    ingest({ ...WIN_BROWSER, liveCap: { mode: "auto", active: false, reason: "idle", detection: true, sources: [] } });
    renderDialog();
    expect(q("sound-quality-live-cap-state")?.textContent).toBe("Most nem korlátoz – a beállított késés is a korlát alatt van");
  });

  it("Linux: a böngészőhöz nincs átíró sor, és a szöveg a régi", () => {
    useSystemStore.setState({ lastStatus: { platform: "linux" } as never });
    ingest({ ...LINUX_AUTO, liveCap: { ...LINUX_AUTO.liveCap, reason: "unknown", sources: [{ app: "firefox", name: "Firefox", kind: "unknown", override: "auto", active: true }] } });
    renderDialog();
    expect(q("live-cap-app-firefox")).toBeNull();
    expect(q("sound-quality-video-warn")?.textContent).toContain("A böngészőt nem ismeri fel");
  });

  it("Mindig hosszú: a figyelmeztetés a Mindig rövid módot ajánlja", () => {
    ingest({ ...LINUX_AUTO, liveCap: { mode: "long", active: false, reason: "manual_long", detection: true, sources: [] } });
    renderDialog();
    expect(q("sound-quality-video-warn")?.textContent).toBe(
      "Videónál a hang késhet a képhez képest. Videóhoz válaszd a Mindig rövid módot."
    );
  });

  it("régebbi motor (nincs liveCap): nincs választó, az általános figyelmeztetés marad", () => {
    ingest({ ...LINUX_AUTO, liveCap: undefined });
    renderDialog();
    expect(q("sound-quality-live-cap")).toBeNull();
    expect(q("sound-quality-video-warn")?.textContent).toContain("válassz kisebb fokozatot");
  });

  it("a motor hibát ad (live_cap_mode): a választó nem mutat átállást, hibasor látszik", () => {
    ingest(LINUX_AUTO);
    renderDialog();
    act(() => q("btn-live-cap-long")!.click());
    act(() => {
      useDspStore.getState().ingestServerMessage({ type: "error", error: "live_cap_mode" } as never);
    });
    expect(q("btn-live-cap-auto")?.getAttribute("aria-pressed")).toBe("true");
    expect(q("btn-live-cap-long")?.getAttribute("aria-pressed")).toBe("false");
    expect(q("sound-quality-live-cap-error")?.textContent).toBe("A motor nem tudta átállítani az élő korlát módját.");
    expect((q("btn-live-cap-long") as HTMLButtonElement).disabled).toBe(false);
  });

  it("macOS (nincs felismerés), Automatikus: egyetlen tipp a Mindig rövid módra, a figyelmeztetésben", () => {
    ingest(MAC_AUTO);
    renderDialog();
    expect(q("sound-quality-live-cap-state")?.textContent).toBe(
      "Most nem korlátoz – ezen a gépen nincs hangforrás-felismerés"
    );
    expect(q("sound-quality-video-warn")?.textContent).toBe(
      "Videónál a hang késhet a képhez képest. Videóhoz válaszd a Mindig rövid módot."
    );
    // ne mondja kétszer: a „Mindig rövid” név csak a gombban és a figyelmeztetésben szerepel
    const dlg = q("dialog-sound-quality")!.textContent ?? "";
    expect(dlg.split("Mindig rövid").length - 1).toBe(2);
  });

  it("Windows (unavailable): a szakasz nem jelenik meg, és a store sem küld üzenetet", () => {
    ingest(WIN);
    renderDialog();
    expect(q("dialog-sound-quality")).not.toBeNull();
    expect(q("sound-quality-live-cap")).toBeNull();
    expect(q("sound-quality-video-warn")?.textContent).toContain("válassz kisebb fokozatot");
    act(() => useDspStore.getState().setLiveCapMode("short"));
    expect(sent).toEqual([]);
  });

  it("jelzősor: a limiter és a loudness a választó feliratát írja (angolul sincs magyar „ki”)", () => {
    ingest(LINUX_CAPPING);
    act(() => root.render(<><QualityNote id="limiter" /><QualityNote id="loudness" /></>));
    expect(q("quality-note-limiter")?.textContent).toBe("Élő úton: None (a 30 ms-os korlát miatt)");
    expect(q("quality-note-loudness")?.textContent).toContain("Élő úton: IIR");
    act(() => useAppStore.setState({ lang: "en" }));
    expect(q("quality-note-limiter")?.textContent).not.toMatch(/\bki\b/);
    expect(q("quality-note-limiter")?.textContent).toContain("None");
  });

  it("loudness, IIR mód: a panel kiírja, hogy 176,4 kHz-től FFT 512 fut; FFT módnál nincs ilyen sor", () => {
    const before = useDspStore.getState().loudness;
    act(() => useDspStore.setState({ loudness: { ...before, mode: 0 } }));
    act(() => root.render(<LoudnessPanel />));
    expect(q("loud-iir-high-rate")?.textContent).toBe(
      "176,4 kHz-től helyette FFT 512 fut (kb. 11 ms késleltetés)."
    );
    act(() => useAppStore.setState({ lang: "en" }));
    expect(q("loud-iir-high-rate")?.textContent).toBe(
      "From 176.4 kHz, FFT 512 runs instead (about 11 ms latency)."
    );
    act(() => useDspStore.setState({ loudness: { ...before, mode: 2 } }));
    expect(q("loud-iir-high-rate")).toBeNull();
    act(() => useDspStore.setState({ loudness: before }));
  });
});
