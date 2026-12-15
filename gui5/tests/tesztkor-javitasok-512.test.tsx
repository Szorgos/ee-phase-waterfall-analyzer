/**
 * A tesztkör J1 és J2 javításai az 5.1.2-es alapon (köztes kiadás, a felújítás nélkül).
 *
 * A tesztkör-ágon ezeket a felület-bejárás fedte; az a bejárás-infrastruktúrára épül, ezért itt kis egység- és
 * komponenstesztek hívják a valódi store-okat és nézeteket. Az EQ fázisgrafikonja külön: `fazisgrafikon.test.ts`.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { GlobalBanners } from "@/components/GlobalBanners";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { radioErrorText, usePlayerStore } from "@/store/playerStore";
import { useStreamerStore } from "@/store/streamerStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { PlayerTab } from "@/views/settings/PlayerTab";
import { StreamerList } from "@/views/settings/StreamerList";
import { OutputsPanel } from "@/views/sound/modules/OutputsPanel";
import { QualityNote } from "@/views/sound/SoundQualityCard";
import type { MultiOutStatus, QualityState, ServerMessage } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const INITIAL = {
  dsp: useDspStore.getState(),
  sys: useSystemStore.getState(),
  player: usePlayerStore.getState(),
  tools: useToolsStore.getState(),
  streamer: useStreamerStore.getState(),
};

const out = (sink: string, enabled: boolean) => ({ sink, band: 0, gain: 0, delay: 0, invert: false, enabled });
const MO: MultiOutStatus = {
  enabled: false,
  mode: "zones",
  slope: 24,
  crossovers: [],
  outputs: [out("fo", true), out("masodik", false)],
};

const quality = (overrides: string[], liveCapMs: number): QualityState => ({
  tier: "custom",
  undo: false,
  liveCapMs,
  live: { ms: 0, overrides, modes: { eq: 0, loudness: 0, mono: 0, subsonic: 0, limiterOversampling: 0 } },
  player: { ms: 0, ownChain: false, modes: { eq: 1, loudness: 0, mono: 0, subsonic: 0, limiterOversampling: 0 } },
  notImplemented: [],
});

let container: HTMLDivElement;
let root: Root;
let sendSpy: ReturnType<typeof vi.spyOn<typeof wsSession, "sendEngineMessage">>;

const sentTypes = () => sendSpy.mock.calls.map((c) => (c[0] as { type: string }).type);
const toastTexts = () => useSystemStore.getState().toasts.map((x) => JSON.stringify(x));
const render = (node: React.ReactNode) => act(() => root.render(node));
const q = <T extends Element = HTMLElement>(sel: string) => container.querySelector(sel) as T | null;

beforeAll(() => {
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
});

beforeEach(() => {
  useDspStore.setState(INITIAL.dsp, true);
  useSystemStore.setState({ ...INITIAL.sys, toasts: [] }, true);
  usePlayerStore.setState(INITIAL.player, true);
  useToolsStore.setState(INITIAL.tools, true);
  useStreamerStore.setState(INITIAL.streamer, true);
  useAppStore.setState({ lang: "hu", activeTargetId: "local", connectionPhase: "connected" });
  sendSpy = vi.spyOn(wsSession, "sendEngineMessage").mockReturnValue(true);
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
  vi.restoreAllMocks();
});

describe("J1: hang nézet", () => {
  it("F6: a Kimenetek kapcsoló első megnyomása állapot nélkül sem vész el (a multiout válasz után megy ki)", () => {
    useDspStore.getState().setModuleEnabled("outputs", true);
    expect(sentTypes()).toEqual(["get_multiout"]);

    useDspStore.getState().ingestServerMessage({ type: "multiout", status: MO } as unknown as ServerMessage);
    const setMsg = sendSpy.mock.calls.map((c) => c[0] as { type: string; enabled?: boolean }).find((m) => m.type === "set_multiout");
    expect(setMsg?.enabled).toBe(true);

    // A következő (nem kért) multiout válasz már nem küld újra
    sendSpy.mockClear();
    useDspStore.getState().ingestServerMessage({ type: "multiout", status: MO } as unknown as ServerMessage);
    expect(sentTypes()).not.toContain("set_multiout");
  });

  it("F4: az IR törlése a Convolvert is kikapcsolja (set_module_convolver 0)", () => {
    useDspStore.setState({ modules: { ...useDspStore.getState().modules, convolver: true } });
    useDspStore.getState().clearIr();
    expect(sendSpy).toHaveBeenCalledWith({ type: "clear_ir" });
    expect(sendSpy).toHaveBeenCalledWith({ type: "set_module_convolver", val: 0 });
    expect(useDspStore.getState().modules.convolver).toBe(false);
  });

  it("F4: a kikapcsolás a felület kapcsolóállásától függetlenül, a clear_ir előtt megy ki", () => {
    useDspStore.getState().clearIr();
    expect(sentTypes()).toEqual(["set_module_convolver", "clear_ir"]);
    expect(sendSpy).toHaveBeenCalledWith({ type: "set_module_convolver", val: 0 });
  });

  it("F19: a 2. kimenet kapcsolójának felirata az állapotot mondja (BE / KI)", () => {
    useDspStore.setState({ multiout: { ...MO, enabled: true } });
    render(<OutputsPanel />);
    const sw = () => Array.from(container.querySelectorAll('[role="switch"].aq-led-switch')).map((b) => b.textContent);
    expect(sw()).toContain("KI");
    act(() => useDspStore.setState({ multiout: { ...MO, enabled: true, outputs: [out("fo", true), out("masodik", true)] } }));
    expect(sw()).toContain("BE");
  });

  it("F9: az élő korlát felirata a motor korlátját mutatja", () => {
    useDspStore.setState({ quality: quality(["eq"], 45) });
    render(<QualityNote id="eq" />);
    expect(container.textContent).toContain("45 ms");
    expect(container.textContent).not.toContain("30 ms");
  });
});

describe("J2: rádió, mentés, lejátszó-beállítások", () => {
  it("F18: ismert kódnál a saját szöveg, ismeretlennél általános szöveg, nem nyers kulcs", () => {
    expect(radioErrorText("hu", "output")).toBe(translate("hu", "lib.r_output"));
    expect(radioErrorText("hu", "valami_uj")).toBe("Ismeretlen hiba (valami_uj).");
    expect(radioErrorText("en", "")).toBe("Unknown error (?).");
  });

  it("F26: a sikertelen rádióműveletről (radio_result ok=false) figyelmeztetés jelenik meg; a sikeresről nem", () => {
    usePlayerStore.getState().ingestServerMessage({ type: "radio_result", ok: true } as unknown as ServerMessage);
    expect(useSystemStore.getState().toasts).toHaveLength(0);
    usePlayerStore.getState().ingestServerMessage({ type: "radio_result", ok: false, error: "output" } as unknown as ServerMessage);
    expect(toastTexts().join()).toContain(translate("hu", "lib.r_output"));
  });

  it("F17: a zenei mappák „Mentve” üzenete csak a motor válasza után jelenik meg; hibánál figyelmeztetés", () => {
    usePlayerStore.getState().saveLibraryRoots(["/zene"]);
    expect(sendSpy).toHaveBeenCalledWith({ type: "library_set_roots", roots: ["/zene"] });
    expect(useSystemStore.getState().toasts).toHaveLength(0);
    usePlayerStore.getState().ingestServerMessage({ type: "library", roots: ["/zene"] } as unknown as ServerMessage);
    expect(toastTexts().join()).toContain(translate("hu", "library.modalTitle"));

    // Egy későbbi library üzenet már nem ad újabb „Mentve”-t
    usePlayerStore.getState().ingestServerMessage({ type: "library", roots: ["/zene"] } as unknown as ServerMessage);
    expect(useSystemStore.getState().toasts).toHaveLength(1);

    useSystemStore.setState({ toasts: [] });
    usePlayerStore.getState().saveLibraryRoots(["/x"]);
    usePlayerStore.getState().ingestServerMessage({ type: "library_error", error: "remote" } as unknown as ServerMessage);
    expect(toastTexts().join()).toContain(translate("hu", "target.remoteForbiddenToast"));
  });

  it("F17: az automatikus profil „Mentve” üzenete a motor válaszára (auto_profile_config) jön", () => {
    const cfg = useToolsStore.getState().autoProfile;
    useToolsStore.getState().saveAutoProfileConfig(cfg, { confirm: true });
    expect(sentTypes()).toContain("set_auto_profile_config");
    expect(useSystemStore.getState().toasts).toHaveLength(0);
    useToolsStore.getState().ingestServerMessage({ type: "auto_profile_config", ...cfg } as unknown as ServerMessage);
    expect(toastTexts().join()).toContain(translate("hu", "profile.autoSwitch"));

    // Megerősítés nélküli (háttér-) mentés után nincs üzenet
    useSystemStore.setState({ toasts: [] });
    useToolsStore.getState().saveAutoProfileConfig(cfg);
    useToolsStore.getState().ingestServerMessage({ type: "auto_profile_config", ...cfg } as unknown as ServerMessage);
    expect(useSystemStore.getState().toasts).toHaveLength(0);
  });

  it("F16: a kiválasztott hálózati lejátszó gombja másodszorra visszavált erre a gépre", () => {
    const device = { id: "uuid:a", name: "Nappali", manufacturer: "", model: "", addrs: [], protocols: [{ kind: "upnp-renderer", port: 0, controllable: true }] };
    useSystemStore.setState({ streamers: { devices: [device], loading: false, error: null, searched: true } } as never);
    const select = vi.fn();
    // A gomb csak ismert céllal látszik; „erre a gépre” = üres azonosító
    useStreamerStore.setState({ select, target: { id: "" } as never });
    render(<StreamerList />);
    const btn = () => q<HTMLButtonElement>('[data-testid="btn-streamer-play-here"]')!;
    act(() => btn().click());
    expect(select).toHaveBeenLastCalledWith("uuid:a");
    act(() => useStreamerStore.setState({ target: { id: "uuid:a" } as never }));
    act(() => btn().click());
    expect(select).toHaveBeenLastCalledWith("");
  });

  it("F25: az Equalizer APO beállítójának sikertelen indítása figyelmeztetést ad (a Promise eredménye számít)", async () => {
    window.aetherOpenApoConfigurator = vi.fn().mockResolvedValue(false) as never;
    useSystemStore.setState({
      lastStatus: { platform: "windows", dspActive: false, pluginExpected: true, dspState: "notLoaded", apoConfigurator: true, device: "DAC" },
    } as never);
    render(<GlobalBanners />);
    const btn = q<HTMLButtonElement>(`button[title="${translate("hu", "engine.apoConfiguratorTitle")}"]`);
    expect(btn).not.toBeNull();
    await act(async () => {
      btn!.click();
      await Promise.resolve();
      await Promise.resolve();
    });
    expect(toastTexts().join()).toContain(translate("hu", "engine.apoConfiguratorFailed"));
    delete (window as { aetherOpenApoConfigurator?: unknown }).aetherOpenApoConfigurator;
  });

  it("F21: lejátszó-képesség nélkül a lejátszó beállításai letiltva, magyarázattal", () => {
    useSystemStore.setState({ audioCaps: {} } as never);
    render(<PlayerTab readOnly={false} isRemote={false} />);
    expect(q('[data-testid="ao-player-unavailable"]')).not.toBeNull();
    expect(q<HTMLSelectElement>('[data-testid="ao-rg-select"]')!.disabled).toBe(true);
    expect(q<HTMLInputElement>('[data-testid="ao-preload"]')!.disabled).toBe(true);

    act(() => useSystemStore.setState({ audioCaps: { player: true } } as never));
    expect(q('[data-testid="ao-player-unavailable"]')).toBeNull();
    expect(q<HTMLSelectElement>('[data-testid="ao-rg-select"]')!.disabled).toBe(false);
  });

  it("F23: kizárólagos mód nélkül a DoP üresen és magyarázattal látszik; a mentett érték megmarad", () => {
    useSystemStore.setState({
      audioCaps: { player: true, exclusive: true, dop: true },
      audioOpts: { ...useSystemStore.getState().audioOpts, exclusive: false, dsdDop: true },
    } as never);
    render(<PlayerTab readOnly={false} isRemote={false} />);
    const dop = () => q<HTMLInputElement>('[data-testid="ao-dsd-dop-chk"]')!;
    expect(dop().checked).toBe(false);
    expect(dop().disabled).toBe(true);
    expect(q('[data-testid="ao-dsd-dop-needs-exclusive"]')).not.toBeNull();
    expect(useSystemStore.getState().audioOpts.dsdDop).toBe(true);

    act(() => useSystemStore.setState({ audioOpts: { ...useSystemStore.getState().audioOpts, exclusive: true } }));
    expect(dop().checked).toBe(true);
    expect(q('[data-testid="ao-dsd-dop-needs-exclusive"]')).toBeNull();
  });
});
