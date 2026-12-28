/**
 * Kompresszor: a számoló réteg, a tároló üzenetei, a láncos profil, és a valódi komponensek kezelése (jsdom). A vászon képét a
 * leadás képei mutatják.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act, type ReactNode } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage, SpectrumMessage } from "@/ws/protocol";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;
const sent: Array<Record<string, unknown>> = [];
const spectrum = new Set<(m: SpectrumMessage) => void>();
vi.mock("@/ws/session", async (orig) => ({
  ...(await orig<typeof import("@/ws/session")>()),
  sendEngineMessage: (msg: ClientMessage) => {
    sent.push(msg as unknown as Record<string, unknown>);
    return true;
  },
  subscribeSpectrum: (f: (m: SpectrumMessage) => void) => {
    spectrum.add(f);
    return () => spectrum.delete(f);
  },
}));

import { COMP_PRESETS, compBandsPatch, compPresetOf, compPresetPatch, DEFAULT_COMPRESSOR, parseCompressor, readCompressorLive } from "@/dsp/compressor";
import { buildProfileChain, chainBoostsWithoutLimiter, sameChain } from "@/dsp/profileChain";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useInspectorDockStore } from "@/store/inspectorDockStore";
import { CompressorInspector } from "@/views/sound/compressor/CompressorInspector";
import { CompressorStage } from "@/views/sound/compressor/CompressorStage";
import { effectNow, momentOf, segments } from "@/views/sound/compressor/TimeStage";
import { useModuleView } from "@/views/sound/useModuleView";

const INITIAL = useDspStore.getState();
let root: Root, host: HTMLDivElement;
beforeAll(() => {
  vm.runInNewContext(fs.readFileSync(path.resolve(__dirname, "../../gui_i18n.js"), "utf8"), { window });
  globalThis.ResizeObserver ??= class {
    observe() {}
    unobserve() {}
    disconnect() {}
  } as never;
});
beforeEach(() => {
  sent.length = 0;
  useDspStore.setState({ ...INITIAL, caps: ["compressor"], hasEngineState: true, modules: { ...INITIAL.modules, compressor: true } }, true);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  host = document.body.appendChild(document.createElement("div"));
  root = createRoot(host);
});
afterEach(() => {
  act(() => root.unmount());
  host.remove();
  vi.useRealTimers();
});
const show = (el: ReactNode) => act(() => root.render(el));
const q = <E extends HTMLElement = HTMLElement>(id: string) => host.querySelector<E>(`[data-testid="${id}"]`)!;
const click = (id: string) => act(() => q(id).click());
const slide = (id: string, v: number) =>
  act(() => {
    const el = q<HTMLInputElement>(id);
    Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, String(v));
    el.dispatchEvent(new Event("input", { bubbles: true }));
  });
const of = (type: string) => sent.filter((m) => m.type === type);
const cx = (over: object = {}) => ({ in: -30, out: -24, ref: -23, gain: [6, -4, 0], level: [-40, -20, -50], ...over });

describe("számoló réteg", () => {
  it("a kész módok a motoréval azonosak (dynamics.hpp, makePreset), és felismerhetők; a mérték szabadon állítható", () => {
    const src = fs.readFileSync(path.resolve(__dirname, "../../include/dynamics.hpp"), "utf8");
    const names = { night: "NightMovie", background: "BackgroundMusic", noisy: "NoisyPlace" } as const;
    for (const p of COMP_PRESETS) {
      const body = src.slice(src.indexOf(`case Preset::${names[p.id]}:`), src.indexOf("break;", src.indexOf(`case Preset::${names[p.id]}:`)));
      const one = (f: string) => Number(new RegExp(`p\\.${f} = ([\\d.]+)f?;`).exec(body)?.[1]);
      const many = (f: string) => new RegExp(`p\\.${f} = \\{([^}]+)\\}`).exec(body)?.[1]?.split(",").map((v) => parseFloat(v));
      expect([one("amountPct"), one("bands"), one("attackMs"), one("releaseMs"), one("maxUpDb"), one("maxDownDb"), one("noiseFloorDb"), one("sidechainHpHz")], p.id).toEqual([
        p.amount, p.bands, p.attack, p.release, p.maxUp, p.maxDown, p.floor, p.sidechain,
      ]);
      expect(many("bandAmountPct"), p.id).toEqual(p.pct);
      if (p.bands > 1) expect(many("xoverHz"), p.id).toEqual(p.xover);
      const full = { ...DEFAULT_COMPRESSOR, ...compPresetPatch(p.id) };
      expect(compPresetOf(full)).toBe(p.id);
      expect(compPresetOf({ ...full, amount: 10 })).toBe(p.id);
      expect(compPresetOf({ ...full, release: 900 })).toBeNull();
    }
    expect(compPresetOf({ ...DEFAULT_COMPRESSOR, ...compBandsPatch(4) })).toBeNull();
  });

  it("a hibás állapotmező az előző értéket hagyja; a hiányos élő érték nem kerül a képre", () => {
    const p = parseCompressor({ amount: "sok", bands: 4, xover: [1, 2], on: [1, 0, 1, 1], pct: [1, 2, 3, 4], match: 0 }, DEFAULT_COMPRESSOR);
    expect(p).toMatchObject({ amount: 65, bands: 4, xover: [160, 2500, 6000], on: [true, false, true, true], pct: [1, 2, 3, 4], match: false });
    expect(readCompressorLive(cx())).toMatchObject({ in: -30 });
    expect(readCompressorLive(cx({ gain: [1], level: [] }))).toBeNull();
    expect(readCompressorLive(undefined)).toBeNull();
  });

  it("a kép pontja: futó modulnál a motor két szintje, kikapcsolva a jel szintje, csendben a kép alja", () => {
    const m = (o: object) => momentOf({ type: "spectrum", rms_l: -20, rms_r: -20, ...o } as SpectrumMessage, 1);
    expect(m({ cx: cx() })).toEqual({ t: 1, in: -30, out: -24, ref: -23 });
    const off = m({});
    expect(off.in).toBeCloseTo(-20, 3);
    expect(off).toMatchObject({ ref: null, out: off.in });
    expect(m({ cx: cx(), rms_l: -120, rms_r: -120 })).toMatchObject({ in: -120, out: -120, ref: -23 });
    const at = (t: number, d: number) => ({ t, in: -30, out: -30 + d, ref: -23 });
    expect(effectNow([at(0, 20), at(1, 4), at(1.2, 6)])).toBeCloseTo(5);
    expect(effectNow([{ t: 0, in: -20, out: -20, ref: null }])).toBe(0);
    // csend: megszakad a vonal; a simítás a szakasz átlagát megtartja, és nem lép át a csenden
    const seg = (t0: number, v: number) => Array.from({ length: 30 }, (_, i) => ({ t: t0 + i * 0.05, in: v + (i % 2 ? 2 : -2), out: v + 3, ref: -23 }));
    const s = segments([...seg(0, -30), { t: 1.6, in: -120, out: -120, ref: -23 }, { t: 2, in: -120, out: -120, ref: -23 }, ...seg(2.1, -10)]);
    expect(s.map((x) => x.length)).toEqual([30, 30]);
    expect(s[0]!.every((x) => Math.abs(x.in + 30) < 0.5 && Math.abs(x.out + 27) < 1e-6)).toBe(true);
    expect(s[1]!.every((x) => Math.abs(x.in + 10) < 0.5)).toBe(true);
  });
});

describe("tároló és profil", () => {
  it("részleges üzenet, A/B, és kikapcsoláskor megszűnik az A/B", () => {
    const s = useDspStore.getState();
    s.setCompressor({ on: [true, false, true, true], attack: 20 });
    expect(of("set_compressor")).toEqual([{ type: "set_compressor", on: [1, 0, 1, 1], attack: 20 }]);
    s.setCompressorCompare(true);
    expect(of("set_compressor_compare")).toEqual([{ type: "set_compressor_compare", compare: 1 }]);
    s.setModuleEnabled("compressor", false);
    expect(of("set_module_compressor")).toEqual([{ type: "set_module_compressor", val: 0 }]);
    expect(useDspStore.getState().compressor).toMatchObject({ compare: false, attack: 20 });
    s.ingestServerMessage({ type: "state", modules: { compressor: 1 }, compressor: { amount: 33, bands: 1 } } as never);
    expect(useDspStore.getState()).toMatchObject({ modules: { compressor: true }, compressor: { amount: 33, bands: 1 } });
  });

  it("láncos profil: benne van a modul, A/B nélkül; a modult nem ismerő lánc eltérés, ha szól; Limiter nélkül figyelmeztet", () => {
    const s = useDspStore.getState();
    const src = { ...s, compressor: { ...DEFAULT_COMPRESSOR, compare: true } };
    const chain = buildProfileChain(src);
    expect(chain.modules?.compressor).toBe(1);
    expect(chain.compressor).toMatchObject({ amount: 65, on: [1, 1, 1, 1], match: 1 });
    expect(chain.compressor).not.toHaveProperty("compare");
    expect(sameChain(chain, buildProfileChain({ ...src, compressor: { ...src.compressor, amount: 64 } }))).toBe(false);
    expect(sameChain(chain, buildProfileChain({ ...src, compressor: { ...src.compressor, match: false } }))).toBe(true);
    const old = { ...chain, modules: { ...chain.modules } };
    delete old.modules.compressor;
    expect(sameChain(old, chain)).toBe(false);
    expect(sameChain(old, buildProfileChain({ ...src, modules: { ...s.modules, compressor: false } }))).toBe(true);
    expect(chainBoostsWithoutLimiter(src)).toBe(true);
    expect(chainBoostsWithoutLimiter({ ...src, modules: { ...src.modules, limiter: true } })).toBe(false);
  });
});

describe("színpad és panel", () => {
  it("egy mód egy kattintás: beállít, és a kikapcsolt modult bekapcsolja; a csúszka mellett a mód kijelölve marad", () => {
    useDspStore.setState({ modules: { ...INITIAL.modules } });
    show(<CompressorStage />);
    expect(host.textContent).toContain("Kapcsold be, vagy válassz egy módot.");
    expect(host.textContent).toContain("A halk részek hallhatók, a hangosak nem ijesztenek meg.");
    expect(host.textContent).toContain("Zenehallgatáshoz érdemes kikapcsolni: a dinamika is a zene része.");
    click("comp-preset-noisy");
    expect(of("set_compressor")[0]).toMatchObject({ amount: 55, bands: 3, xover: [180, 3000, 6000], maxUp: 15, sidechain: 80 });
    expect(of("set_module_compressor")).toEqual([{ type: "set_module_compressor", val: 1 }]);
    slide("comp-amount", 40);
    expect(of("set_compressor").at(-1)).toEqual({ type: "set_compressor", amount: 40 });
    expect(q("comp-preset-noisy").getAttribute("aria-pressed")).toBe("true");
    act(() => useDspStore.getState().setCompressor({ release: 900 }));
    expect(q("comp-preset-own").getAttribute("aria-current")).toBe("true");
    expect(q("comp-latency").textContent).toBe("Késés: 0 ms");
  });

  it("a pillanatnyi hatás kiírása: emel, visszavesz, semleges; Limiter-figyelmeztetés a meglévő jelzéssel", () => {
    vi.useFakeTimers({ toFake: ["performance"] });
    show(<CompressorStage />);
    const feed = (o: object, peak = -10) => {
      vi.advanceTimersByTime(700);
      act(() => spectrum.forEach((f) => f({ type: "spectrum", rms_l: -20, rms_r: -20, peak_l: peak, peak_r: peak, peak, cx: cx(o) } as SpectrumMessage)));
    };
    feed({ in: -30, out: -24 });
    expect(q("comp-now").textContent).toBe("+6 dB emelPillanatnyi hatás");
    feed({ in: -8, out: -12.4 });
    expect(q("comp-now").textContent).toContain("−4 dB visszavesz");
    feed({ in: -20, out: -20.3 });
    expect(q("comp-now").textContent).toContain("0 dB semleges");
    expect(q("comp-clip")).toBeNull();
    feed({}, 0.4);
    expect(q("comp-clip").textContent).toContain("Kapcsold be a Limitert.");
    click("comp-clip-limiter");
    expect(of("set_module_limiter")).toEqual([{ type: "set_module_limiter", val: 1 }]);
  });

  it("panel: egyben nincs sávfül; több sávnál fül, ki/be, mérték, élő jelző; további négy beállítás", () => {
    show(<CompressorInspector />);
    expect(host.textContent).toContain("Csak az összehasonlításnál hat: az Eredeti ugyanolyan átlagos hangerőn szól.");
    // Az Esti film (az alap) egyben szabályoz; a sávok egy kattintásra vannak
    expect(compPresetOf(useDspStore.getState().compressor)).toBe("night");
    expect(q("comp-band-0")).toBeNull();
    expect(host.textContent).toContain("A teljes hangtartományt egyben egyenlíti ki");
    click("comp-bands-3");
    expect(of("set_compressor").at(-1)).toMatchObject({ bands: 3, xover: [160, 2500, 6000], pct: [100, 100, 100, 100] });
    expect([0, 1, 2].map((i) => q(`comp-band-${i}`).textContent)).toEqual(["Mély", "Közép", "Magas"]);
    act(() => spectrum.forEach((f) => f({ type: "spectrum", cx: cx() } as SpectrumMessage)));
    expect(q("comp-live").textContent).toContain("+6 dB emel");
    act(() => void q("comp-band-0").dispatchEvent(new KeyboardEvent("keydown", { key: "ArrowRight", bubbles: true })));
    expect(document.activeElement).toBe(q("comp-band-1"));
    expect(q("comp-live").textContent).toContain("−4 dB visszavesz");
    slide("comp-band-pct", 50);
    expect(of("set_compressor").at(-1)).toEqual({ type: "set_compressor", pct: [100, 50, 100, 100] });
    click("comp-band-on");
    expect(of("set_compressor").at(-1)).toEqual({ type: "set_compressor", on: [1, 0, 1, 1] });
    click("comp-bands-1");
    expect(of("set_compressor").at(-1)).toMatchObject({ bands: 1, on: [1, 1, 1, 1] });
    expect(q("comp-band-0")).toBeNull();
    click("btn-comp-more");
    expect(host.textContent).toContain("További beállítások (4)");
    slide("input-comp-floor", -50);
    expect(of("set_compressor").at(-1)).toEqual({ type: "set_compressor", floor: 50 });
    click("comp-ab-original");
    expect(of("set_compressor_compare")).toEqual([{ type: "set_compressor_compare", compare: 1 }]);
  });

  it("saját nézet csak akkor, ha a motor ismeri a modult; kapcsolat nélkül minden vezérlő tiltva", () => {
    let seen: string | null = null;
    const Probe = () => {
      seen = useModuleView();
      return null;
    };
    useInspectorDockStore.setState({ dock: "end", isDrawer: false });
    useDspStore.setState({ selectedModule: "compressor", moduleParamsOpen: true });
    show(<Probe />);
    expect(seen).toBe("docked");
    act(() => useDspStore.setState({ caps: ["harmonics"] }));
    expect(seen).toBeNull();
    useAppStore.setState({ connectionPhase: "disconnected" });
    show(<CompressorInspector />);
    expect(q<HTMLFieldSetElement>("compressor-inspector").disabled).toBe(true);
  });
});
