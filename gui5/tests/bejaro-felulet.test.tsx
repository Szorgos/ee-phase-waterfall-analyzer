/**
 * A bejáró próba (2026-12-28) felületi hibái: EQ-küldés húzás közben, az „Útonkénti EQ” görbéje megnyitáskor, a
 * „Bitpontos” jelvény és a kimenet hangereje, az üres sávtáblázat felirata, a görgő és a számmezők.
 * A valódi tároló és a valódi komponensek futnak; csak a WebSocket küldése és a vászon rajzfelülete van elfogva.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { NumberField } from "@/components/NumberField";
import { SignalPathCard } from "@/components/SignalPathCard";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { useStreamerStore } from "@/store/streamerStore";
import { useSystemStore } from "@/store/systemStore";
import { detectVolumeDoubt } from "@/utils/signalPathBadge";
import { DspCard } from "@/views/nowplaying/DspCard";
import { EqBandTable } from "@/views/sound/EqBandTable";
import { EqInspectorPanel } from "@/views/sound/EqInspectorPanel";
import { WayEqDialog } from "@/views/sound/WayEqDialog";
import type { EngineStatusMessage, EqBandPayload } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const INITIAL_DSP = useDspStore.getState();
const band = (gain: number): EqBandPayload => ({ type: 1, mode: 0, slope: 0, freq: 1000, gain, q: 1, width: 4 });

let host: HTMLDivElement;
let root: Root;
let sendSpy: ReturnType<typeof vi.spyOn<typeof wsSession, "sendEngineMessage">>;

const render = (node: React.ReactNode) => act(() => root.render(node));
const byId = (id: string) => document.querySelector<HTMLElement>(`[data-testid="${id}"]`);
const sentGains = () =>
  sendSpy.mock.calls
    .map((c) => c[0] as unknown as { type: string; bands: EqBandPayload[] })
    .filter((m) => m.type === "set_eq")
    .map((m) => m.bands[0]!.gain);

function setInput(el: HTMLInputElement, value: string) {
  const setter = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!;
  act(() => {
    setter.call(el, value);
    el.dispatchEvent(new Event("input", { bubbles: true }));
  });
}

beforeAll(() => {
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8"), sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
});

beforeEach(() => {
  localStorage.clear();
  useDspStore.setState(INITIAL_DSP, true);
  useAppStore.setState({ lang: "hu", activeTargetId: "local", connectionPhase: "connected", masterBypass: false });
  useStreamerStore.setState({ target: null });
  sendSpy = vi.spyOn(wsSession, "sendEngineMessage").mockImplementation((() => true) as never);
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
});

afterEach(() => {
  act(() => root.unmount());
  host.remove();
  vi.useRealTimers();
  vi.restoreAllMocks();
});

describe("Equalizer: húzás közben is megy az érték a motornak", () => {
  const setup = () => {
    vi.useFakeTimers();
    useDspStore.setState((s) => ({
      hasEngineState: true,
      modules: { ...s.modules, eq: true },
      bands: [band(-18)],
      selectedBandIndex: 0,
    }));
  };

  it("16 ms-onkénti mozdulatoknál kb. 40 ms-onként a legfrissebb érték megy ki, és a legutolsó is", () => {
    setup();
    let lastCount = 0;
    let since = 0;
    let maxGap = 0;
    for (let i = 1; i <= 60; i++) {
      const gain = -18 + i * 0.25;
      useDspStore.getState().updateActiveBands((prev) => prev.map((b) => ({ ...b, gain })));
      vi.advanceTimersByTime(16);
      since += 16;
      const now = sentGains();
      if (now.length !== lastCount) {
        expect(now.at(-1)).toBe(gain);
        maxGap = Math.max(maxGap, since);
        since = 0;
        lastCount = now.length;
      }
    }
    // 960 ms húzás: 40–48 ms-onként egy üzenet
    expect(lastCount).toBeGreaterThanOrEqual(18);
    expect(lastCount).toBeLessThanOrEqual(24);
    expect(maxGap).toBeLessThanOrEqual(64);

    // Az utolsó mozdulat értéke elengedés után is kimegy, utána csend
    useDspStore.getState().updateActiveBands((prev) => prev.map((b) => ({ ...b, gain: -1 })));
    vi.advanceTimersByTime(40);
    expect(sentGains().at(-1)).toBe(-1);
    const total = sentGains().length;
    vi.advanceTimersByTime(500);
    expect(sentGains().length).toBe(total);
  });

  it("az oldalsó panel Erősítés csúszkáján is", () => {
    setup();
    render(<EqInspectorPanel />);
    const slider = byId("slider-band-gain") as HTMLInputElement;
    for (let i = 1; i <= 20; i++) {
      setInput(slider, String(-18 + i * 0.5));
      act(() => void vi.advanceTimersByTime(16));
    }
    expect(sentGains().length).toBeGreaterThanOrEqual(5);
    act(() => void vi.advanceTimersByTime(40));
    expect(sentGains().at(-1)).toBe(-8);
  });
});

describe("Útonkénti EQ: a görbe már megnyitáskor látszik", () => {
  it("az ablak megnyitása után, minden további változás nélkül rajzol", () => {
    let lines = 0;
    const ctx = new Proxy({} as Record<string, unknown>, {
      get: (o, k: string) => {
        if (k in o) return o[k];
        if (k === "measureText") return () => ({ width: 20 });
        if (k === "lineTo") return () => void lines++;
        return () => undefined;
      },
    });
    vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockImplementation((() => ctx) as never);
    useDspStore.setState({
      multiout: {
        enabled: true,
        mode: "crossover",
        slope: 24,
        crossovers: [80],
        outputs: [0, 1].map((b) => ({ sink: "k", band: b, gain: 0, delay: 0, invert: false, enabled: true })),
        response: { freqs: [20, 200, 2000, 20000], sum: [0, 0, 0, 0], ways: [[0, 0, 0, 0], [0, 0, 0, 0]] },
      } as never,
    });
    render(<WayEqDialog />);
    expect(byId("wayeq-canvas")).toBeNull();
    act(() => useDspStore.getState().openWayEq(0));
    expect(byId("wayeq-canvas")).not.toBeNull();
    expect(lines).toBeGreaterThan(10);
  });
});

describe("„Bitpontos” jelvény és a kimenet hangereje", () => {
  const status = (volume: unknown, p: Record<string, unknown> = {}) =>
    ({
      type: "status",
      platform: "linux",
      path: { transparent: true, playerRate: 0, ...p },
      volume,
    }) as unknown as EngineStatusMessage;

  it("a motor állapotmezőiből csak a biztos eset marad kétség nélkül", () => {
    expect(detectVolumeDoubt(status({ level: 1, muted: false }))).toBeNull();
    // PipeWire / megosztott mód: nem tudni, ki halkít
    expect(detectVolumeDoubt(status({ level: 0.5, muted: false }))).toBe("volume");
    expect(detectVolumeDoubt(status({ level: 0.99, muted: false }))).toBe("volume");
    expect(detectVolumeDoubt(status({ level: 1.2, muted: false }))).toBe("volume");
    expect(detectVolumeDoubt(status({ level: 1, muted: true }))).toBe("volume");
    // Kizárólagos mód: digitális hangerő, illetve a hangkártya saját (hardveres) hangereje
    expect(detectVolumeDoubt(status({ level: 0.5, digital: true }, { exclusive: { active: true } }))).toBe("volume");
    expect(detectVolumeDoubt(status({ level: 0.5 }, { exclusive: { active: true } }))).toBeNull();
    expect(detectVolumeDoubt(status({ level: 0.5 }, { exclusive: { active: false } }))).toBe("volume");
    // DoP / natív DSD
    expect(detectVolumeDoubt(status({ level: 0.5 }, { dop: { active: true } }))).toBeNull();
    // Nem olvasható
    expect(detectVolumeDoubt(status(undefined))).toBe("volumeUnknown");
    expect(detectVolumeDoubt(null)).toBe("volumeUnknown");
  });

  it("a mezők a motor forrásában is így vannak", () => {
    const src = (f: string) => fs.readFileSync(path.resolve(process.cwd(), "..", f), "utf8");
    expect(src("src/pipewire_plugin.cpp")).toContain('\\"digital\\":true');
    const win = src("windows/engine/aether_engine.cpp");
    expect(win).toContain('\\"digital\\":true');
    // Hardveres hangerőnél a motor a végpont hangerejét küldi, `digital` nélkül: erre épül a kizárólagos eset
    expect(win).toContain("(excl || bridgeExcl || held) && !dop && !playerDsp.hardwareVolume()");
    expect(win).toContain("digitalVolume ? playerDsp.volumeJson() : endpointVolumeJson(");
  });

  it("50%-on egyik jelvény sem mond bitpontosat, és az ok olvasható; 100%-on visszajön", () => {
    usePlayerStore.setState((s) => ({ media: { ...s.media, available: false, playing: false, fmt: null } }));
    const show = (volume: unknown, p?: Record<string, unknown>) =>
      act(() => useSystemStore.setState({ lastStatus: status(volume, p) }));
    show({ level: 0.5, muted: false });
    render(
      <>
        <DspCard />
        <SignalPathCard />
      </>
    );
    const badges = ["np-dsp-state-badge", "signal-path-badge"].map((id) => byId(id)!);
    const kinds = () => badges.map((b) => b.dataset.signalKind);
    const why = "Nem biztos, hogy bitpontos: a kimenet hangereje nem 100%.";
    expect(kinds()).toEqual(["live", "live"]);
    expect(badges.map((b) => b.title)).toEqual([why, why]);
    expect(byId("signal-path-volume-note")?.textContent).toBe(why);

    show({ level: 1, muted: false });
    expect(kinds()).toEqual(["bitperfect", "bitperfect"]);
    expect(badges.map((b) => b.title)).toEqual(["", ""]);
    expect(byId("signal-path-volume-note")).toBeNull();

    show(undefined);
    expect(kinds()).toEqual(["live", "live"]);
    expect(byId("signal-path-volume-note")?.textContent).toContain("nem olvasható");

    // Ha a lánc amúgy is módosít, nem a hangerő az ok: nincs félrevezető magyarázat
    show({ level: 0.5, muted: false }, { transparent: false });
    expect(kinds()).toEqual(["live", "live"]);
    expect(byId("signal-path-volume-note")).toBeNull();
  });
});

describe("Üres sávtáblázat", () => {
  it("a saját gombjára is utal, a gomb tényleges feliratával, minden nyelven", () => {
    useDspStore.setState((s) => ({ hasEngineState: true, modules: { ...s.modules, eq: true }, bands: [] }));
    // Üresen magától csukva van; a felhasználó kinyitotta
    localStorage.setItem("aqulify_eq_band_table_open", "1");
    render(<EqBandTable />);
    const langs = Object.keys(window.AQ_I18N!);
    expect(langs.length).toBe(23);
    for (const lang of langs) {
      act(() => useAppStore.setState({ lang: lang as never }));
      const button = document.querySelector(".aq-eq-table-add")!.textContent!.trim();
      const text = document.querySelector(".aq-eq-table-empty")!.textContent!;
      expect(button.length, lang).toBeGreaterThan(1);
      expect(text, lang).toContain(button);
      expect(text, lang).not.toContain("{");
    }
  });
});

describe("Egérgörgő a kijelölt számmező fölött", () => {
  const wheel = (el: Element) => {
    const e = new WheelEvent("wheel", { deltaY: 120, bubbles: true, cancelable: true });
    act(() => void el.dispatchEvent(e));
    return e;
  };

  it("a mező léptetése letiltva, a panel görög, az érték, a fókusz és a félkész szöveg marad", async () => {
    // A valódi indulás (main.tsx) teszi fel az őrt; #root nélkül felület nem indul
    await import("@/main");
    const onChange = vi.fn();
    render(
      <div data-testid="panel" style={{ overflowY: "auto" }}>
        <NumberField value={1150} min={10} max={24000} onChange={onChange} data-testid="szam" />
        <input type="range" data-testid="csuszka" />
      </div>
    );
    const input = byId("szam") as HTMLInputElement;
    const panel = byId("panel")!;

    // Fókusz nélkül a böngésző saját görgetése fut, nem nyúlunk bele
    expect(wheel(input).defaultPrevented).toBe(false);

    act(() => input.focus());
    expect(wheel(input).defaultPrevented).toBe(true);
    expect(panel.scrollTop).toBe(120);
    expect(input.value).toBe("1150");
    expect(document.activeElement).toBe(input);

    setInput(input, "2");
    onChange.mockClear();
    wheel(input);
    expect(input.value).toBe("2");
    expect(onChange).not.toHaveBeenCalled();

    // Más elemet nem érint, és a fókusz elhagyása után a mezőt sem
    act(() => byId("csuszka")!.focus());
    expect(wheel(byId("csuszka")!).defaultPrevented).toBe(false);
    expect(wheel(input).defaultPrevented).toBe(false);
  }, 30000);
});
