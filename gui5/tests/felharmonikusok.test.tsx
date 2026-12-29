/**
 * Felharmonikusok (M3): a számoló réteg, a tároló üzenetei, a láncos profil, és a valódi komponensek kezelése (jsdom).
 * A vászon képét a leadás képei mutatják; itt az állapot, az üzenetek, a feliratok és a billentyűzet áll.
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

import {
  addedRatio,
  audiblePct,
  bandAt,
  behaviourPatch,
  curveNow,
  DEFAULT_HARMONICS,
  harmonicsForProfile,
  hasEffect,
  MAX_PCT,
  mergeHarmonics,
  MOODS,
  moodOf,
  moodPatch,
  moveXover,
  parseHarmonics,
  rebandPatch,
} from "@/dsp/harmonics";
import { buildProfileChain, sameChain } from "@/dsp/profileChain";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useInspectorDockStore } from "@/store/inspectorDockStore";
import { usePlayerStore } from "@/store/playerStore";
import { HarmonicsInspector } from "@/views/sound/harmonics/HarmonicsInspector";
import { HarmonicsStage } from "@/views/sound/harmonics/HarmonicsStage";
import { stageColumn } from "@/views/sound/harmonics/MoodStage";
import { curveAt } from "@/views/sound/harmonics/TubeStage";
import { useModuleView } from "@/views/sound/useModuleView";

const INITIAL = useDspStore.getState();
let root: Root;
let host: HTMLDivElement;

beforeAll(() => {
  const src = fs.readFileSync(path.resolve(__dirname, "../../gui_i18n.js"), "utf8");
  vm.runInNewContext(src, { window });
  globalThis.ResizeObserver ??= class {
    observe() {}
    unobserve() {}
    disconnect() {}
  } as never;
});
beforeEach(() => {
  sent.length = 0;
  useDspStore.setState({ ...INITIAL, caps: ["harmonics"], hasEngineState: true, modules: { ...INITIAL.modules, harmonics: true } }, true);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  host = document.body.appendChild(document.createElement("div"));
  root = createRoot(host);
});
afterEach(() => {
  act(() => root.unmount());
  host.remove();
});

const show = (el: ReactNode) => act(() => root.render(el));
const q = <E extends HTMLElement = HTMLElement>(id: string) => host.querySelector<E>(`[data-testid="${id}"]`)!;
const click = (id: string) => act(() => q(id).click());
const key = (el: HTMLElement, k: string) =>
  act(() => void el.dispatchEvent(new KeyboardEvent("keydown", { key: k, bubbles: true, cancelable: true })));
const slide = (id: string, v: number) =>
  act(() => {
    const el = q<HTMLInputElement>(id);
    Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, String(v));
    el.dispatchEvent(new Event("input", { bubbles: true }));
  });
const feed = (m: Partial<SpectrumMessage>) => act(() => spectrum.forEach((f) => f({ type: "spectrum", ...m })));
const of = (type: string) => sent.filter((m) => m.type === type);

describe("számoló réteg", () => {
  it("a hangulatok felismerhetők, módosítás után „saját”", () => {
    for (const m of MOODS) expect(moodOf(mergeHarmonics(DEFAULT_HARMONICS, moodPatch(m.id)))).toBe(m.id);
    const p = mergeHarmonics(DEFAULT_HARMONICS, moodPatch("tape"));
    expect(moodOf({ ...p, pct: p.pct.map((r, b) => (b === 1 ? [2, 9.5, 0, 3] : r)) })).toBeNull();
    expect(moodOf({ ...p, xover: [150, 1100, 5000, 10000] })).toBeNull();
    expect(moodOf({ ...p, amount: 40, dynamics: 0 })).toBe("tape");
    // A hangulat a viselkedést is hozza: a Fényes magas Egyenletes, a többi Hangerővel erősödő; a mértékek a motor határán belül
    expect(MOODS.filter((m) => moodPatch(m.id).dynamics === 0).map((m) => m.id)).toEqual(["bright"]);
    // A Meleg középhang ereje az alsó középsávban van, a 3. sávban (2–4,5 kHz-re eső kísérőhangok) csak kevés
    const mid = MOODS.find((m) => m.id === "midrange")!.pct;
    expect(mid[2]![0]).toBeLessThanOrEqual(mid[1]![0]! / 4);
    // A C++ zörejpróbája (test_harmonics.cpp, testOnsets) ugyanezeket a számokat méri
    const cpp = fs.readFileSync(path.resolve(__dirname, "../../src/test_harmonics.cpp"), "utf8");
    const table = cpp.slice(cpp.indexOf("a gui5/src/dsp/harmonics.ts MOODS táblája")).split("};")[0]!.split("\n").slice(1, 8);
    expect(table.map((l) => l.match(/\{ [\d.f, ]+ \}/g)!.map((r) => r.replace(/[{}f\s]/g, "").split(",").map(Number)))).toEqual(MOODS.map((m) => m.pct));
    expect(MOODS.every((m) => m.pct.every((r) => r.every((v, k) => v <= MAX_PCT[k]!)))).toBe(true);
  });

  it("az alapbeállítás a motoréval azonos (param_block.hpp)", () => {
    const src = fs.readFileSync(path.resolve(__dirname, "../../include/param_block.hpp"), "utf8");
    const rows = /harmPct\[kHarmMaxBands\]\[4\] = \{(.*)\};/.exec(src)![1]!.match(/\{[^{}]+\}/g)!.map((r) => r.replace(/[{}f\s]/g, "").split(",").map(Number));
    expect(rows).toEqual(DEFAULT_HARMONICS.pct);
    expect(Number(/harmDynamics = (\d);/.exec(src)![1])).toBe(DEFAULT_HARMONICS.dynamics);
  });

  it("Egyenletesre váltva a mérték 30 %-ra áll, visszavonható; a Fényes magashoz nem nyúl", () => {
    const loud = mergeHarmonics(DEFAULT_HARMONICS, { ...moodPatch("lowmid"), amount: 80 });
    const a = behaviourPatch(loud, 0, null, "P");
    expect(a).toEqual({ patch: { dynamics: 0, amount: 30 }, eased: { from: 80, profile: "P" } });
    const even = mergeHarmonics(loud, a.patch);
    // vissza: a régi mérték, de csak ha közben nem nyúlt hozzá, és nem váltott profilt
    expect(behaviourPatch(even, 1, a.eased, "P").patch).toEqual({ dynamics: 1, amount: 80 });
    expect(behaviourPatch({ ...even, amount: 45 }, 1, a.eased, "P").patch).toEqual({ dynamics: 1 });
    expect(behaviourPatch(even, 1, a.eased, "Q").patch).toEqual({ dynamics: 1 });
    // újra rákattintva nem veszti el a régit; 30 % alatt nem emel
    expect(behaviourPatch(even, 0, a.eased, "P").eased).toEqual(a.eased);
    expect(behaviourPatch({ ...loud, amount: 20 }, 0, null, "P")).toEqual({ patch: { dynamics: 0 }, eased: null });
    const bright = mergeHarmonics(DEFAULT_HARMONICS, { ...moodPatch("bright"), amount: 100, dynamics: 1 });
    expect(behaviourPatch(bright, 0, null, "P")).toEqual({ patch: { dynamics: 0 }, eased: null });
  });

  it("a sávhatár a szomszédnál megáll (1,25-szörös távolság), a széleken 40 Hz és 14 kHz", () => {
    expect(moveXover(DEFAULT_HARMONICS, 1, 100)[1]).toBe(188);
    expect(moveXover(DEFAULT_HARMONICS, 1, 9000)[1]).toBe(4000);
    expect(moveXover(DEFAULT_HARMONICS, 0, 5)[0]).toBe(40);
    expect(moveXover(DEFAULT_HARMONICS, 2, 99999)[2]).toBe(14000);
  });

  it("sávszám-váltásnál az új sáv a helyén lévő régi értékeit kapja", () => {
    const p = mergeHarmonics(DEFAULT_HARMONICS, { pct: [[1, 0, 0, 0], [2, 0, 0, 0], [3, 0, 0, 0], [4, 0, 0, 0], [9, 9, 8, 6]] });
    const five = mergeHarmonics(p, rebandPatch(p, 5));
    expect(five.xover).toEqual([120, 500, 2200, 7000]);
    expect(five.pct.map((r) => r[0])).toEqual([1, 2, 3, 3, 4]);
    expect(mergeHarmonics(p, rebandPatch(p, 3)).pct.slice(0, 3).map((r) => r[0])).toEqual([1, 2, 4]);
  });

  it("a hozzáadott rész a spektrumból és a mértékből jön; önálló sávnál, 0 %-nál és kikapcsolva semmi", () => {
    // Lapos −45 dBFS-es spektrum: az arány maga a beállított mérték
    const levels = new Array<number>(160).fill(0.5);
    const p = mergeHarmonics(DEFAULT_HARMONICS, { pct: DEFAULT_HARMONICS.pct.map(() => [10, 5, 0, 0]) });
    const r = addedRatio(p, 3000, levels, 10);
    expect(r.even).toBeCloseTo(0.1, 5);
    expect(r.odd).toBeCloseTo(0.05, 5);
    expect(audiblePct({ ...p, solo: 1 }, 2)).toEqual([0, 0, 0, 0]);
    expect(bandAt(p, 999)).toBe(1);
    expect(hasEffect({ ...p, amount: 0 })).toBe(false);
    const c = stageColumn(p, true, 3000, { type: "spectrum", levels, f0: 10 });
    expect(c.even).toBeGreaterThan(c.base);
    expect(c.odd).toBeGreaterThan(c.even);
    expect(stageColumn(p, false, 3000, { type: "spectrum", levels, f0: 10 }).odd).toBe(c.base);
  });

  it("a hibás állapotmező az előző értéket hagyja", () => {
    const p = parseHarmonics({ amount: "sok", pct: [[1, 2]], xover: [1, 2, 3], on: [1, 0, 1, 1, 0], tube: { drive: 71.5 } }, DEFAULT_HARMONICS);
    expect(p.amount).toBe(100);
    expect(p.pct).toBe(DEFAULT_HARMONICS.pct);
    expect(p.xover).toBe(DEFAULT_HARMONICS.xover);
    expect(p.on).toEqual([true, false, true, true, false]);
    expect(p.tube).toEqual({ ...DEFAULT_HARMONICS.tube, drive: 71.5 });
  });

  it("az ellenütemű görbe a munkapont eltolódásával vált; régi motornál és egyvégűnél a nyugalmi marad", () => {
    const m = { y: [-1, 0, 1], shifts: [0, 1, 2.5], curves: [[-1, 0, 1], [-0.9, 0, 0.9], [-0.6, 0, 0.6]] };
    expect(curveNow(m)).toBe(m.y);
    expect(curveNow(m, 0.5)[2]).toBeCloseTo(0.95);
    expect(curveNow(m, 1.75)[2]).toBeCloseTo(0.75);
    expect(curveNow(m, 9)[2]).toBeCloseTo(0.6);
    expect(curveNow({ y: m.y }, 2)).toBe(m.y);
  });

  it("a jelleggörbe köztes pontja egyenes közelítés", () => {
    const m = { x: [-1, 0, 1], y: [-0.8, 0, 1.1] };
    expect(curveAt(m, 0.5)).toBeCloseTo(0.55);
    expect(curveAt(m, -0.5)).toBeCloseTo(-0.4);
    expect(curveAt(m, 1)).toBeCloseTo(1.1);
  });
});

describe("tároló és profil", () => {
  it("részleges üzenet, A/B, és kikapcsoláskor megszűnik az A/B és az önálló sáv", () => {
    const s = useDspStore.getState();
    s.setHarmonics({ on: [true, false, true, true, true], solo: 3 });
    expect(of("set_harmonics")).toEqual([{ type: "set_harmonics", on: [1, 0, 1, 1, 1], solo: 3 }]);
    s.setHarmonicsCompare(true);
    expect(of("set_harmonics_compare")).toEqual([{ type: "set_harmonics_compare", compare: 1 }]);
    s.setModuleEnabled("harmonics", false);
    expect(of("set_module_harmonics")).toEqual([{ type: "set_module_harmonics", val: 0 }]);
    expect(useDspStore.getState().harmonics).toMatchObject({ solo: 0, compare: false });
  });

  it("a motor állapota, késése és jelleggörbéje bekerül a tárolóba", () => {
    const s = useDspStore.getState();
    s.ingestServerMessage({ type: "state", modules: { harmonics: 1 }, harmonics: { mode: 1, amount: 30, tube: { topology: 1, drive: 50, mismatch: 2, load: 3 } } } as never);
    expect(useDspStore.getState().harmonics).toMatchObject({ mode: 1, amount: 30, tube: { topology: 1, drive: 50, mismatch: 2, load: 3 } });
    s.ingestServerMessage({ type: "status", harmonics: { latencyMs: 1.21 } } as never);
    expect(useDspStore.getState().harmonicsLatencyMs).toBe(1.21);
    s.ingestServerMessage({ type: "status" } as never);
    expect(useDspStore.getState().harmonicsLatencyMs).toBeNull();
    s.ingestServerMessage({ type: "harmonics_model", topology: 1, drive: 50, mismatch: 2, x: [-1, 0, 1], y: [-1, 0, 1], load: null } as never);
    expect(useDspStore.getState().harmonicsModel?.x).toHaveLength(3);
  });

  it("láncos profil: benne van a modul, A/B és önálló sáv nélkül; a modult nem ismerő lánc eltérés, ha szól", () => {
    const s = useDspStore.getState();
    const src = { ...s, harmonics: { ...DEFAULT_HARMONICS, solo: 2, compare: true, amount: 45 } };
    const chain = buildProfileChain(src);
    expect(chain.modules?.harmonics).toBe(1);
    expect(chain.harmonics).toMatchObject({ amount: 45, match: 1, on: [1, 1, 1, 1, 1] });
    expect(chain.harmonics).not.toHaveProperty("solo");
    expect(chain.harmonics).not.toHaveProperty("compare");
    expect(sameChain(chain, buildProfileChain(src))).toBe(true);
    expect(sameChain(chain, buildProfileChain({ ...src, harmonics: { ...src.harmonics, amount: 46 } }))).toBe(false);
    const old = { ...chain, modules: { ...chain.modules } };
    delete old.modules.harmonics;
    delete old.harmonics;
    expect(sameChain(old, chain)).toBe(false);
    expect(sameChain(old, buildProfileChain({ ...src, modules: { ...s.modules, harmonics: false } }))).toBe(true);
    expect(parseHarmonics(harmonicsForProfile(src.harmonics), DEFAULT_HARMONICS)).toMatchObject({ amount: 45, solo: 0, compare: false });
  });
});

describe("színpad és panel", () => {
  it("egy hangulat egy kattintás: beállít, és a kikapcsolt modult bekapcsolja", () => {
    useDspStore.setState({ modules: { ...INITIAL.modules } });
    show(<HarmonicsStage />);
    expect(host.textContent).toContain("Kapcsold be, vagy válassz egy hangulatot.");
    expect(q("harm-mood-lowmid").textContent).toContain("Sűrű mélyközép");
    click("harm-mood-tape");
    expect(of("set_harmonics")[0]).toMatchObject({ bands: 4, solo: 0, pct: [[2.5, 10, 0, 2.5], [2.5, 11, 0, 3.5], [1, 6, 0, 2.5], [0, 2.5, 0, 0], [0, 2.5, 0, 0]], dynamics: 1 });
    expect(of("set_module_harmonics")).toEqual([{ type: "set_module_harmonics", val: 1 }]);
    expect(q("harm-mood-tape").getAttribute("aria-pressed")).toBe("true");
    expect(host.textContent).toContain("Számított kép, a hozzáadott részt felnagyítva mutatjuk.");
    slide("harm-amount", 55);
    expect(of("set_harmonics").at(-1)).toEqual({ type: "set_harmonics", amount: 55 });
    expect(q<HTMLInputElement>("harm-amount-num").value).toBe("55");
  });

  it("a kép billentyűzettel is használható: alaphang nyíllal, sávhatár nyíllal", () => {
    act(() => useDspStore.getState().setHarmonics({ pct: DEFAULT_HARMONICS.pct.map(() => [10, 5, 0, 0]) }));
    show(<HarmonicsStage />);
    const status = () => host.querySelector('[role="status"].sr-only')!.textContent;
    key(q("harm-plot"), "ArrowRight");
    expect(status()).toBe("466 Hz → 932 Hz (2., páros); 466 Hz → 1,4 kHz (3., páratlan)");
    key(q("harm-plot"), "Escape");
    expect(status()).toBe("");
    sent.length = 0;
    key(q("harm-xover-1"), "ArrowRight");
    expect(of("set_harmonics")).toEqual([{ type: "set_harmonics", xover: [150, 1029, 5000, 10000] }]);
    expect(q("harm-xover-1").getAttribute("aria-valuetext")).toBe("1 kHz");
  });

  it("túlvezérlésnél a meglévő jelzés szól, és a gomb bekapcsolja a Limitert; bekapcsolt Limiternél nincs", () => {
    show(<HarmonicsStage />);
    expect(q("harm-clip")).toBeNull();
    feed({ rms_l: -3, rms_r: -3, peak_l: 0.2, peak_r: -1, peak: 0.2 });
    expect(q("harm-clip").textContent).toContain("A csúcsok elérhetik a határt.");
    click("harm-clip-limiter");
    expect(of("set_module_limiter")).toEqual([{ type: "set_module_limiter", val: 1 }]);
    expect(q("harm-clip")).toBeNull();
  });

  it("csöves modell: a motor görbéjét kéri, és az élő értékeket a jelszint feliratával mutatja", () => {
    act(() => useDspStore.getState().setHarmonics({ mode: 1, tube: { topology: 1, drive: 100 / 1.5 } }));
    show(<HarmonicsStage />);
    expect(of("get_harmonics_model").length).toBeGreaterThan(0);
    act(() => useDspStore.getState().ingestServerMessage({ type: "harmonics_model", topology: 1, drive: 66.67, mismatch: 1, x: [-1, 0, 1], y: [-1.066, 0, 1.059], shifts: [0, 2], curves: [[-1.066, 0, 1.059], [-1, 0, 1]], load: null } as never));
    expect(q("harm-db-3").textContent).toBe("–");
    expect(q("harm-bars-note").textContent).toBe("Az élő értékekhez indíts el egy zenét.");
    feed({ hx: { in: 0.5, db: [-59.9, -45.8, null, -76.1], shift: 1 } });
    expect(host.querySelector('[data-testid="harm-curve"]')!.getAttribute("d")).toContain(`200 ${100 - (1.0295 / (1.066 * 1.04)) * 100}`);
    expect(["2", "3", "4", "5"].map((k) => q(`harm-db-${k}`).textContent)).toEqual(["−60 dB", "−46 dB", "< −120 dB", "−76 dB"]);
    expect(q("harm-bars-note").textContent).toBe("A modell értékei ekkora jelszintnél");
    expect(parseFloat(q("harm-dot").style.left)).toBeCloseTo(75);
    expect(host.textContent).not.toMatch(/ultraline/i);
    click("harm-tube-single");
    expect(of("set_harmonics").at(-1)).toEqual({ type: "set_harmonics", tube: { topology: 0 } });
  });

  it("a valósághű határ egyvégűnél a névleges kivezérlés, ellenüteműnél 59 %; fölötte a felirat kimondja", () => {
    const label = () => q("harm-tube-stage").querySelectorAll("figcaption span")[1]!.textContent;
    const drive = (topology: number, d: number) => act(() => useDspStore.getState().setHarmonics({ mode: 1, tube: { topology, drive: d } }));
    drive(1, 59);
    show(<HarmonicsStage />);
    expect(label()).toBe("Valósághű");
    drive(1, 60);
    expect(label()).toBe("Erősebb, mint a valóságban");
    expect(host.querySelector<HTMLElement>(".aq-harm-scale")!.style.gridTemplateColumns).toBe("59% 1fr");
    drive(0, 66);
    expect(label()).toBe("Valósághű");
  });

  it("„Mi ez?”: négy lap, nyíllal lapozható, Esc bezár; a csövesnél három, a visszacsatolás mondatával", () => {
    show(<HarmonicsStage />);
    click("btn-harm-about");
    expect(host.textContent).toContain("Minden hangnak vannak kísérőhangjai.");
    key(q("harm-about"), "ArrowRight");
    expect(host.textContent).toContain("A párosak lágyabbak");
    click("harm-about-page-4");
    expect(host.textContent).toContain("Kevesebb gyakran több.");
    key(q("harm-about"), "Escape");
    expect(q("harm-about")).toBeNull();
    act(() => useDspStore.getState().setHarmonics({ mode: 1 }));
    click("btn-harm-about");
    click("harm-about-page-2");
    expect(host.textContent).toContain("a valódi ellenütemű erősítők többsége visszacsatolt");
    expect(q("harm-about-page-4")).toBeNull();
  });

  it("panel: sávfülek nyíllal, sávonkénti mérték, önálló sáv, sávszám", () => {
    show(<HarmonicsInspector />);
    expect([0, 1, 2, 3].map((i) => q(`harm-band-${i}`).textContent)).toEqual(["Mély", "Mélyközép", "Felső közép", "Magas"]);
    act(() => q("harm-band-0").click());
    key(q("harm-band-0"), "ArrowRight");
    expect(q("harm-band-1").getAttribute("aria-selected")).toBe("true");
    expect(document.activeElement).toBe(q("harm-band-1"));
    slide("harm-pct-3", 7.5);
    expect((of("set_harmonics").at(-1)!.pct as number[][])[1]).toEqual([8, 7.5, 1.5, 0]);
    expect(q<HTMLInputElement>("harm-pct-5").max).toBe("6");
    click("btn-harm-solo");
    expect(of("set_harmonics").at(-1)).toEqual({ type: "set_harmonics", solo: 2 });
    click("btn-harm-solo");
    expect(of("set_harmonics").at(-1)).toEqual({ type: "set_harmonics", solo: 0 });
    click("harm-band-on");
    expect(of("set_harmonics").at(-1)).toEqual({ type: "set_harmonics", on: [1, 0, 1, 1, 1] });
    click("btn-harm-more");
    click("harm-bands-5");
    expect(of("set_harmonics").at(-1)).toMatchObject({ bands: 5, xover: [120, 500, 2200, 7000] });
    expect(q("harm-band-4").textContent).toBe("Magas");
  });

  it("az Egyenletesre váltás a csúszka alatt kiírja, hogy a mérték átállt, és egy gombbal visszavonható; hangulatváltás is visszaadja", () => {
    act(() => useDspStore.getState().setHarmonics({ ...moodPatch("lowmid"), amount: 80 }));
    show(<><HarmonicsStage /><HarmonicsInspector /></>);
    expect(q("harm-eased")).toBeNull();
    click("harm-dynEven");
    expect(of("set_harmonics").at(-1)).toEqual({ type: "set_harmonics", dynamics: 0, amount: 30 });
    expect(q("harm-eased").textContent).toContain("ezért a mérték 80%-ról 30%-ra állt.");
    click("btn-harm-eased-undo");
    expect(of("set_harmonics").at(-1)).toEqual({ type: "set_harmonics", dynamics: 1, amount: 80 });
    expect(q("harm-eased")).toBeNull();
    // Kézi állítás után a jelzés eltűnik
    click("harm-dynEven");
    act(() => useDspStore.getState().setHarmonics({ amount: 50 }));
    expect(q("harm-eased")).toBeNull();
    act(() => useDspStore.getState().setHarmonics({ dynamics: 1, amount: 80 }));
    click("harm-dynEven");
    click("harm-mood-tape");
    expect(useDspStore.getState().harmonics).toMatchObject({ dynamics: 1, amount: 80 });
  });

  it("új hangulatnál a legtöbbet hozzáadó sáv nyílik ki; a kézzel választott sáv és a módosítás közben is marad", () => {
    const open = () => [0, 1, 2, 3].findIndex((i) => q(`harm-band-${i}`).getAttribute("aria-selected") === "true");
    show(<><HarmonicsStage /><HarmonicsInspector /></>);
    expect(open()).toBe(1);
    const want = { bright: 3, bass: 0, presence: 2, tape: 1, midrange: 1, lowmid: 1 } as const;
    for (const [m, b] of Object.entries(want)) {
      click(`harm-mood-${m}`);
      expect(open(), m).toBe(b);
    }
    click("harm-band-3");
    slide("harm-pct-2", 4.5);
    expect(q<HTMLInputElement>("harm-pct-2-num").value).toBe("4,5");
    slide("harm-amount", 40);
    expect(open()).toBe(3);
    click("harm-mood-bass");
    expect(open()).toBe(0);
  });

  it("a számok a felület nyelvének tizedesjelével állnak", () => {
    useDspStore.setState({ harmonicsLatencyMs: 1.12, harmonics: mergeHarmonics(DEFAULT_HARMONICS, { xover: [150, 1600, 5000, 10000] }) });
    show(<><HarmonicsStage /><HarmonicsInspector /></>);
    expect(q("harm-latency").textContent).toBe("Késés: 1,1 ms");
    expect(host.textContent).toContain("150 Hz – 1,6 kHz");
    act(() => useAppStore.setState({ lang: "en" }));
    expect(q("harm-latency").textContent).toContain("1.1 ms");
    expect(host.textContent).toContain("150 Hz – 1.6 kHz");
  });

  it("panel: a csőpár-eltérés csak ellenüteműnél, a visszahatás kikapcsolva indul, bekapcsolva közepes", () => {
    act(() => useDspStore.getState().setHarmonics({ mode: 1 }));
    show(<HarmonicsInspector />);
    expect(q("btn-harm-more")).toBeNull();
    expect(q("harm-load").getAttribute("aria-checked")).toBe("false");
    click("harm-load");
    expect(of("set_harmonics").at(-1)).toEqual({ type: "set_harmonics", tube: { load: 2 } });
    act(() => useDspStore.getState().setHarmonics({ tube: { topology: 1 } }));
    click("btn-harm-more");
    expect(q("harm-mismatch-1").getAttribute("aria-pressed")).toBe("true");
  });

  it("a modul saját nézete: oldalt „docked”, fiókban „drawer”, alul és nyitott sornál nincs; a „‹ DSP-lánc” visszavisz", () => {
    const seen: Array<string | null> = [];
    const Probe = () => {
      seen.push(useModuleView());
      return null;
    };
    useDspStore.setState({ selectedModule: "harmonics", moduleParamsOpen: true });
    useInspectorDockStore.setState({ dock: "end", isDrawer: false });
    show(<><Probe /><HarmonicsInspector /></>);
    expect(seen.at(-1)).toBe("docked");
    act(() => useInspectorDockStore.setState({ isDrawer: true }));
    expect(seen.at(-1)).toBe("drawer");
    act(() => useInspectorDockStore.setState({ dock: "bottom", isDrawer: false }));
    expect(seen.at(-1)).toBeNull();
    act(() => useInspectorDockStore.setState({ dock: "end" }));
    act(() => usePlayerStore.setState({ queuePanelInSound: true }));
    expect(seen.at(-1)).toBeNull();
    act(() => usePlayerStore.setState({ queuePanelInSound: false }));
    expect(seen.at(-1)).toBe("docked");
    expect(q("harm-name").textContent).toBe("Felharmonikusok");   // a panel megmondja, melyik modulé, bármi van a színpadon
    click("btn-harm-back");
    expect(useDspStore.getState().moduleParamsOpen).toBe(false);
    expect(seen.at(-1)).toBeNull();
  });

  it("kapcsolat nélkül minden vezérlő tiltva", () => {
    useAppStore.setState({ connectionPhase: "disconnected" });
    show(<HarmonicsInspector />);
    expect(q<HTMLFieldSetElement>("harmonics-inspector").disabled).toBe(true);
  });
});
