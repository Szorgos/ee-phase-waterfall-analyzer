/**
 * Hálózati lejátszó mint cél (streamer 2. fázis, 4. lépés): a valódi tárolók és komponensek, a motor felé küldött
 * üzenetek elfogásával. A feliratok a legenerált gui_i18n.js-ből jönnek.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act, type ReactNode } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { GlobalBanners } from "@/components/GlobalBanners";
import { PlayerBar } from "@/components/PlayerBar";
import { SignalPathCard } from "@/components/SignalPathCard";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { STREAMER_HOLD_MS, useStreamerStore } from "@/store/streamerStore";
import { useSystemStore } from "@/store/systemStore";
import { buildNowPlayingViewSlots } from "@/views/NowPlayingView";
import { RadioPane } from "@/views/library/RadioPane";
import { StreamerList } from "@/views/settings/StreamerList";
import type { ClientMessage, ServerMessage, StreamerDevice } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

// A munkamenet bekötésének próbájához: a WebSocket-kliens helyett csak a visszahívásokat kapjuk el.
const clientHooks = vi.hoisted(() => ({
  current: null as null | { onPhaseChange: (p: string, port: number | null) => void; onMessage: (m: unknown) => void },
}));
vi.mock("@/ws/client", () => ({
  AqulifyWsClient: class {
    constructor(hooks: never) {
      clientHooks.current = hooks;
    }
    start() {}
    stop() {}
    send() {
      return true;
    }
    sendBinary() {
      return true;
    }
    setTarget() {}
    reconnectNow() {}
  },
}));

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const repoFile = (rel: string) => fs.readFileSync(path.resolve(process.cwd(), "..", rel), "utf8");

const DEVICES: StreamerDevice[] = [
  {
    id: "uuid:amp",
    name: "Nappali",
    manufacturer: "Próba",
    model: "R1",
    addrs: ["10.0.0.5"],
    protocols: [
      { kind: "upnp-renderer", port: 1400, controllable: true, sink: { known: true, maxRate: 192000, rateBasis: "stated" } },
    ],
  },
  {
    id: "uuid:dac",
    name: "Iroda",
    manufacturer: "",
    model: "",
    addrs: ["10.0.0.6"],
    protocols: [{ kind: "upnp-renderer", port: 1400, controllable: true, sink: { known: true, maxRate: 0, rateBasis: "none" } }],
  },
  {
    id: "uuid:box",
    name: "Konyha",
    manufacturer: "",
    model: "",
    addrs: ["10.0.0.7"],
    protocols: [{ kind: "raop", port: 7000, controllable: false }],
  },
];

const target = (extra: Record<string, unknown> = {}) =>
  ({
    type: "streamer_target",
    id: "uuid:amp",
    name: "Nappali",
    mode: "file",
    status: "playing",
    volume: 0.4,
    muted: false,
    fixedVolume: false,
    ...extra,
  }) as unknown as ServerMessage;

const localTarget = () => target({ id: "", name: "", status: "idle", volume: undefined, muted: undefined });

describe("Streamer-cél a felületen", () => {
  let container: HTMLDivElement;
  let root: Root;
  let sent: ClientMessage[];

  beforeAll(() => {
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(repoFile("gui_i18n.js"), sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  });

  beforeEach(() => {
    localStorage.clear();
    sent = [];
    vi.spyOn(wsSession, "sendEngineMessage").mockImplementation((m) => {
      sent.push(m);
      return true;
    });
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    useAppStore.setState({ lang: "hu", activeTargetId: "local", connectionPhase: "connected", activeView: "cover" });
    useSystemStore.setState({
      lastStatus: null,
      toasts: [],
      streamers: { devices: [], loading: false, error: null, searched: false },
    });
    usePlayerStore.setState({
      media: {
        available: true,
        live: false,
        app: "Aqulify",
        title: "Első szám",
        artist: "Előadó",
        album: "",
        playing: true,
        position: 3,
        positionAtMs: Date.now(),
        duration: 100,
        artId: "",
        fmt: null,
        can: { play: false, pause: true, previous: true, next: true, seek: true },
      },
      volumeAvailable: true,
      volumeLevel: 1,
      volumeMuted: false,
      queueIndex: 2,
      queueCount: 5,
      radioStatus: {},
      radioItems: [{ id: "r1", name: "Rádió 1", url: "http://x/" }],
    });
    useStreamerStore.getState().reset();
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    useStreamerStore.getState().reset();
    vi.useRealTimers();
    vi.restoreAllMocks();
  });

  const render = (node: ReactNode) => act(() => root.render(node));
  const ingest = (msg: ServerMessage) => act(() => useStreamerStore.getState().ingestServerMessage(msg));
  const byId = <T extends HTMLElement = HTMLElement>(id: string) => document.querySelector<T>(`[data-testid="${id}"]`);
  const click = (el: Element | null) => {
    expect(el).not.toBeNull();
    act(() => (el as HTMLElement).click());
  };

  it("streamer_target nélkül nincs kimenetválasztó; a helyi célnál van, streamer-sor nélkül", () => {
    render(<PlayerBar />);
    expect(byId("btn-output-picker")).toBeNull();
    ingest(localTarget());
    expect(byId("btn-output-picker")).not.toBeNull();
    expect(byId("player-streamer")).toBeNull();
    expect(byId("player-volume-pct")!.textContent).toBe("100%");
  });

  it("másik gép vezérlésekor nincs kimenetválasztó", () => {
    render(<PlayerBar />);
    ingest(localTarget());
    act(() => useAppStore.setState({ activeTargetId: "pi" }));
    expect(byId("btn-output-picker")).toBeNull();
  });

  it("streamer-célnál a sáv az állapotot, a hangerő a lejátszóét mutatja és oda küld", () => {
    render(<PlayerBar />);
    ingest(target());
    expect(byId("player-streamer")!.textContent).toContain("Lejátszás itt: Nappali · Szól");
    expect(byId("player-volume-pct")!.textContent).toBe("40%");
    expect(byId("player-streamer-retry")).toBeNull();

    act(() => {
      byId("player-volume-box")!.dispatchEvent(new WheelEvent("wheel", { deltaY: -100, bubbles: true }));
    });
    expect(sent).toContainEqual({ type: "set_volume", level: 0.41 });
    expect(byId("player-volume-pct")!.textContent).toBe("41%");
    // a helyi hangerő nem változik
    expect(usePlayerStore.getState().volumeLevel).toBe(1);
  });

  it("a kapcsolódás felirata a betöltött számtól függ", () => {
    render(<PlayerBar />);
    ingest(target({ status: "connecting" }));
    expect(byId("player-streamer")!.textContent).toContain("Várakozás a lejátszóra…");
    act(() => usePlayerStore.setState({ media: { ...usePlayerStore.getState().media, available: false } }));
    expect(byId("player-streamer")!.textContent).toContain("Kapcsolódás…");
  });

  it("a némítás gomb csak ismert állapotnál látszik; a nyugtázatlan érték visszaáll", () => {
    render(<PlayerBar />);
    ingest(target({ muted: undefined }));
    expect(byId("player-mute")).toBeNull();

    vi.useFakeTimers();
    ingest(target());
    click(byId("player-mute"));
    expect(sent).toContainEqual({ type: "set_volume", muted: true });
    expect(byId("player-volume-pct")!.textContent).toBe("0%");
    // a motor nem erősíti meg (a lejátszó elutasította): a gomb a valós állapotra áll vissza
    act(() => vi.advanceTimersByTime(STREAMER_HOLD_MS));
    expect(byId("player-volume-pct")!.textContent).toBe("40%");
    expect(byId("player-mute")!.getAttribute("aria-label")).toBe("Némítás");

    // megerősített némítás megmarad
    ingest(target({ muted: true }));
    expect(byId("player-volume-pct")!.textContent).toBe("0%");
    expect(byId("player-mute")!.getAttribute("aria-label")).not.toBe("Némítás");
  });

  it("némított lejátszón a hangerő állítása feloldja a némítást", () => {
    ingest(target({ muted: true }));
    useStreamerStore.getState().setVolume(0.5);
    expect(sent).toContainEqual({ type: "set_volume", level: 0.5, muted: false });
  });

  it("fix hangerő és ismeretlen hangerő", () => {
    render(<PlayerBar />);
    ingest(target({ fixedVolume: true }));
    expect(byId("player-volume-fixed")!.textContent).toBe("Fix hangerő");
    expect(byId("player-volume-slider")).toBeNull();
    act(() => useStreamerStore.getState().setVolume(0.5));
    expect(sent.filter((m) => m.type === "set_volume")).toHaveLength(0);

    ingest(target({ volume: undefined }));
    expect(byId("player-volume-box")!.textContent).toBe("—");
  });

  it("hiba: „Újra” betöltött számnál a számot indítja, különben a lejátszót választja újra", () => {
    render(<PlayerBar />);
    ingest(target({ status: "error", error: "no_fetch" }));
    expect(byId("player-streamer")!.textContent).toContain("TCP 47825");
    click(byId("player-streamer-retry"));
    expect(sent).toEqual([{ type: "queue_jump", index: 2 }]);

    sent.length = 0;
    act(() => usePlayerStore.setState({ media: { ...usePlayerStore.getState().media, available: false } }));
    click(byId("player-streamer-retry"));
    expect(sent).toEqual([{ type: "streamer_select", id: "uuid:amp", mode: "file" }]);
  });

  it("minden hibakódnak van felirata; az ismeretlen kód általános szöveget kap", () => {
    render(<PlayerBar />);
    const codes = [
      "format",
      "resource",
      "transition",
      "action",
      "file",
      "no_fetch",
      "unreachable",
      "not_found",
      "not_renderer",
      "no_route",
      "port_busy",
      "server",
      "renderer",
      "instance",
      "valami_uj",
    ];
    for (const code of codes) {
      ingest(target({ status: "error", error: code }));
      expect(byId("player-streamer")!.textContent, code).not.toContain("streamer.");
    }
    expect(byId("player-streamer")!.textContent).toContain("A lejátszó hibát jelzett.");
  });

  it("a formátumhiba egyszer szól buborékban is", () => {
    ingest(target());
    ingest(target({ status: "error", error: "format" }));
    ingest(target({ status: "error", error: "format" }));
    expect(useSystemStore.getState().toasts.map((x) => x.text)).toEqual(["A lejátszó ezt a formátumot nem fogadja."]);
  });

  it("az átugrott számot megnevezi: növekedésenként egyszer, az első üzenetnél nem", () => {
    const texts = () => useSystemStore.getState().toasts.map((x) => x.text);
    const skip = (seq: number, extra: Record<string, unknown> = {}) =>
      target({ skipped: { seq, count: 1, reason: "format", title: "Tavasz", ...extra } });

    // az oldal betöltésekor a motor egy korábbi átugrást is jelenthet: arról nem szólunk
    ingest(skip(3));
    expect(texts()).toEqual([]);

    ingest(skip(4));
    ingest(skip(4));
    ingest(skip(4, { title: "Más" }));
    expect(texts()).toEqual(["Kihagyva: „Tavasz”. A lejátszó ezt a formátumot nem fogadja."]);

    // a következő értesítés az előző helyére lép
    ingest(skip(6, { count: 2, reason: "file", title: "Nyár" }));
    expect(texts()).toEqual(["2 szám kihagyva, az utolsó: „Nyár”. A fájlt nem lehet átadni a lejátszónak."]);
  });

  it("átugrás: cím nélkül az ok látszik; célváltás után az új célnál is szól; mező nélküli motornál nem", () => {
    const texts = () => useSystemStore.getState().toasts.map((x) => x.text);
    ingest(target());
    ingest(localTarget());
    ingest(target({ id: "uuid:dac" }));
    expect(texts()).toEqual([]);
    ingest(target({ id: "uuid:dac", skipped: { seq: 9, count: 1, reason: "resource", title: "" } }));
    expect(texts()).toEqual(["A lejátszó nem éri el a fájlt."]);
  });

  it("az átugrás angolul, a címben lévő {reason} és $ szó szerint marad", () => {
    useAppStore.setState({ lang: "en" });
    ingest(target());
    ingest(target({ skipped: { seq: 1, count: 1, reason: "format", title: "A$$ {reason}" } }));
    expect(useSystemStore.getState().toasts.map((x) => x.text)).toEqual([
      "Skipped: “A$$ {reason}”. The player does not accept this format.",
    ]);
  });

  it("a választó: első megnyitáskor keres, listáz, és választáskor leállítja a rádiót", () => {
    render(<PlayerBar />);
    ingest(localTarget());
    click(byId("btn-output-picker"));
    expect(sent).toEqual([{ type: "discover_streamers" }]);
    act(() =>
      useSystemStore.getState().ingestServerMessage({ type: "streamers", devices: DEVICES } as unknown as ServerMessage),
    );

    const choices = [...document.querySelectorAll('[data-testid="output-choice"]')];
    expect(choices.map((c) => c.getAttribute("data-output-id"))).toEqual(["", "uuid:amp", "uuid:dac"]);
    expect(choices[1]!.textContent).toContain("Próba · R1 · legfeljebb 192 kHz");
    expect(choices[2]!.textContent).toContain("ráta ismeretlen");
    expect(choices[0]!.getAttribute("aria-pressed")).toBe("true");
    expect(byId("output-uncontrollable")!.textContent).toContain("csak felismerés");
    expect(byId("output-picker")!.textContent).toContain("Hálózati lejátszó (kísérleti).");

    sent.length = 0;
    act(() => usePlayerStore.setState({ radioStatus: { state: "playing", station: "r1" } }));
    click(choices[1]!);
    expect(sent).toEqual([{ type: "radio_stop" }, { type: "streamer_select", id: "uuid:amp", mode: "file" }]);
    expect(byId("output-picker")).toBeNull();
  });

  it("a választó: vissza erre a gépre; a már kiválasztottra nem küld", () => {
    useStreamerStore.getState().ingestServerMessage(target());
    useStreamerStore.getState().select("uuid:amp");
    expect(sent).toEqual([]);
    useStreamerStore.getState().select("");
    expect(sent).toEqual([{ type: "streamer_select", id: "", mode: "file" }]);
  });

  it("jelút: streamer-célnál kihagyott DSP és a lejátszó neve, „Bitpontos” nélkül", () => {
    useSystemStore.setState({
      lastStatus: { type: "status", path: { transparent: true }, device: "Helyi DAC", sr: 96000 } as never,
    });
    render(<SignalPathCard />);
    ingest(localTarget());
    expect(byId("signal-path-card")!.textContent).toContain("Helyi DAC");

    ingest(target());
    const text = byId("signal-path-card")!.textContent!;
    expect(text).toContain("kihagyva (eredeti fájl)");
    expect(text).toContain("Nappali");
    expect(text).toContain("Első szám");
    expect(text).not.toContain("Helyi DAC");
    expect(text).not.toContain("Bitpontos");
    expect(text).not.toContain("96 kHz");
  });

  it("Most szól: „Eredeti fájl” jelvény és mondat a gyorskártyán", () => {
    render(buildNowPlayingViewSlots().stage);
    ingest(target());
    expect(byId("cover-state-badge")!.textContent).toBe("Eredeti fájl");
    expect(byId("cover-streamer-note")!.textContent).toContain("csak ezen a gépen hatnak");
  });

  it("sávok: a tudnivaló a Hangzás nézetben, a hiba minden nézetben, Linuxon a tűzfalparanccsal", () => {
    render(<GlobalBanners />);
    ingest(target());
    expect(byId("banner-streamer-note")).toBeNull();
    act(() => useAppStore.setState({ activeView: "sound" }));
    expect(byId("banner-streamer-note")!.textContent).toContain("a(z) Nappali lejátszón szól");

    act(() => useAppStore.setState({ activeView: "library" }));
    ingest(target({ status: "error", error: "no_fetch" }));
    expect(byId("banner-streamer-error")!.textContent).not.toContain("firewall-cmd");
    act(() => useSystemStore.setState({ lastStatus: { type: "status", platform: "linux" } as never }));
    expect(byId("banner-streamer-error")!.textContent).toContain("sudo firewall-cmd --permanent --add-service=aqulify");
    click(byId("btn-streamer-to-local"));
    expect(sent).toContainEqual({ type: "streamer_select", id: "", mode: "file" });
  });

  it("rádió: streamer-célnál nem indítható, magyarázattal", () => {
    render(<RadioPane />);
    ingest(localTarget());
    expect(byId<HTMLButtonElement>("radio-play-r1")!.disabled).toBe(false);
    ingest(target());
    expect(byId<HTMLButtonElement>("radio-play-r1")!.disabled).toBe(true);
    expect(byId("radio-streamer-note")!.textContent).toContain("A rádió csak ezen a gépen tud szólni");
  });

  it("Beállítások: „Lejátszás itt” csak a vezérelhetőkön", () => {
    useSystemStore.setState({ streamers: { devices: DEVICES, loading: false, error: null, searched: true } });
    render(<StreamerList />);
    expect(byId("btn-streamer-play-here")).toBeNull();
    ingest(localTarget());
    const buttons = [...document.querySelectorAll('[data-testid="btn-streamer-play-here"]')];
    expect(buttons).toHaveLength(2);
    click(buttons[1]!);
    expect(sent).toEqual([{ type: "streamer_select", id: "uuid:dac", mode: "file" }]);
  });

  it("a munkamenet bekötése: az üzenet a tárolóba jut, a kapcsolat megszakadásakor törlődik", () => {
    vi.restoreAllMocks();
    const stop = wsSession.startEngineSession();
    try {
      clientHooks.current!.onMessage(target());
      expect(useStreamerStore.getState().target?.name).toBe("Nappali");
      clientHooks.current!.onPhaseChange("connecting", null);
      expect(useStreamerStore.getState().target).toBeNull();
    } finally {
      stop();
    }
  });

  it("angolul is teljes", () => {
    useAppStore.setState({ lang: "en" });
    render(<PlayerBar />);
    ingest(target({ status: "taken" }));
    expect(byId("player-streamer")!.textContent).toContain("Playing on: Nappali · Another app is controlling it.");
  });
});
