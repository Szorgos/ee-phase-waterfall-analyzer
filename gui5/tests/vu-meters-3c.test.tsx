import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { DEFAULT_VU_REF_DBFS, needleAngleDeg, PEAK_LAMP_DB, vuFraction, vuToFraction } from "@/analog/analogMath";
import { DEFAULT_ANALOG_STYLES, loadAnalogStyles, loadVuRef, STORAGE_VU_REF } from "@/analog/analogSettings";
import { PlayerBar } from "@/components/PlayerBar";
import { STORAGE_PLAYER_LEVEL_METER, useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { THEME_OPTIONS } from "@/theme/themes";
import { GeneralTab } from "@/views/settings/GeneralTab";
import { AnalogStage } from "@/views/sound/AnalogStage";
import { VU_LAYOUT } from "@/views/sound/analog/geometry";
import type { SpectrumMessage } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

// ---- Valódi tokens.css + analog.css kontraszt-kiértékelése (mind a 18 témára) ----
const tokensCss = fs
  .readFileSync(path.resolve(__dirname, "../src/styles/tokens.css"), "utf8")
  .replace(/\/\*[\s\S]*?\*\//g, "");
const analogCss = fs
  .readFileSync(path.resolve(__dirname, "../src/styles/analog.css"), "utf8")
  .replace(/\/\*[\s\S]*?\*\//g, "");
const combinedCss = `${tokensCss}\n${analogCss}`;

function resolveThemeVars(theme: string): Record<string, string> {
  const mode = theme.endsWith("-light") ? "light" : "dark";
  const vars: Record<string, string> = {};
  for (const m of combinedCss.matchAll(/([^{}]+)\{([^{}]*)\}/g)) {
    const sels = m[1]!.split(",").map((s) => s.trim());
    const applies = sels.some(
      (s) =>
        (s === ":root" && mode === "dark") ||
        s === `:root[data-theme="${theme}"]` ||
        s === `:root[data-theme$="-${mode}"]`
    );
    if (!applies) continue;
    for (const d of m[2]!.matchAll(/(--[\w-]+)\s*:\s*([^;]+);/g)) {
      vars[d[1]!] = d[2]!.trim();
    }
  }
  return vars;
}

const lin = (c: number) => ((c /= 255) <= 0.04045 ? c / 12.92 : ((c + 0.055) / 1.055) ** 2.4);
function luminance(hex: string): number {
  const h = hex.replace("#", "");
  const [r, g, b] = [0, 2, 4].map((i) => parseInt(h.slice(i, i + 2), 16)) as [number, number, number];
  return 0.2126 * lin(r) + 0.7152 * lin(g) + 0.0722 * lin(b);
}
function contrast(a: string, b: string): number {
  const [hi, lo] = [luminance(a), luminance(b)].sort((p, q) => q - p) as [number, number];
  return (hi + 0.05) / (lo + 0.05);
}

const VU_LED_CONTRAST_PAIRS: ReadonlyArray<readonly [string, string, string, number]> = [
  ["VU skála / közép", "--vu-ink", "--vu-face-1", 4.5],
  ["VU skála / széle", "--vu-ink", "--vu-face-2", 4.5],
  ["VU felirat / széle", "--vu-ink-2", "--vu-face-2", 4.5],
  ["VU ref / pivot-1", "--vu-ink-2", "--vu-pivot-1", 4.5],
  ["VU ref / pivot-2", "--vu-ink-2", "--vu-pivot-2", 4.5],
  ["VU piros szám / közép", "--vu-red", "--vu-face-1", 4.5],
  ["VU piros szám / széle", "--vu-red", "--vu-face-2", 4.5],
  ["VU tű / közép", "--vu-needle", "--vu-face-1", 3.0],
  ["VU tű / széle", "--vu-needle", "--vu-face-2", 3.0],
  ["VU tűhegy / közép", "--vu-needle-tip", "--vu-face-1", 3.0],
  ["VU csúcslámpa / foglalat", "--vu-lamp-on", "--vu-lamp-socket", 3.0],
  ["LED normál / ágy", "--led-lo", "--led-well", 3.0],
  ["LED meleg / ágy", "--led-mid", "--led-well", 3.0],
  ["LED csúcs / ágy", "--led-hi", "--led-well", 3.0],
  ["LED csúcstartó / ágy", "--led-peak-mk", "--led-well", 3.0],
  ["LED csúcstartó / off-seg", "--led-peak-mk", "--led-off-seg", 3.0],
  ["LED CLIP aktív szöveg", "--led-clip-ink", "--led-clip-bg", 4.5],
  ["LED CLIP inaktív szöveg", "--ink-muted", "--led-clip-off-bg", 4.5],
  ["LED skálaszám / ágy", "--ink-muted", "--led-well", 4.5],
  ["LED −18 kiemelés / ágy", "--accent-text", "--led-well", 4.5],
];

describe("V3 3c: --vu-* és --led-* tokenek kontrasztja mind a 18 témán", () => {
  it("18 téma × 20 pár = 360 kontrasztmérés, 0 hiba (szöveg ≥ 4,5:1, grafika ≥ 3,0:1)", () => {
    expect(THEME_OPTIONS).toHaveLength(18);
    let checked = 0;
    for (const theme of THEME_OPTIONS) {
      const vars = resolveThemeVars(theme.id);
      for (const [label, fg, bg, minRatio] of VU_LED_CONTRAST_PAIRS) {
        const cFg = vars[fg];
        const cBg = vars[bg];
        expect(cFg, `${theme.id} ${fg}`).toMatch(/^#[0-9a-f]{6}$/i);
        expect(cBg, `${theme.id} ${bg}`).toMatch(/^#[0-9a-f]{6}$/i);
        const r = contrast(cFg!, cBg!);
        expect(r, `${theme.id} ${label} (${fg}/${bg} = ${r.toFixed(2)})`).toBeGreaterThanOrEqual(minRatio);
        checked++;
      }
    }
    expect(checked).toBe(360);
  });
});

describe("V3 3c: Tömör kártya VU, LED-sáv, 15 fps Alacsony grafika és kompakt lejátszósáv-csík", () => {
  let container: HTMLDivElement;
  let root: Root;
  let listeners: Set<(m: SpectrumMessage) => void>;
  let subscribeCalls: number;
  let rafQueue: Array<FrameRequestCallback>;
  let now: number;

  beforeAll(() => {
    const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(code, sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  });

  beforeEach(() => {
    localStorage.clear();
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    listeners = new Set();
    subscribeCalls = 0;
    rafQueue = [];
    now = 10_000;

    vi.spyOn(wsSession, "subscribeSpectrum").mockImplementation((l) => {
      subscribeCalls++;
      listeners.add(l);
      return () => {
        listeners.delete(l);
      };
    });
    vi.spyOn(wsSession, "sendEngineMessage").mockReturnValue(true);
    vi.spyOn(window, "requestAnimationFrame").mockImplementation((cb) => {
      rafQueue.push(cb);
      return rafQueue.length;
    });
    vi.spyOn(window, "cancelAnimationFrame").mockImplementation(() => {});
    vi.spyOn(performance, "now").mockImplementation(() => now);
    vi.spyOn(Date, "now").mockImplementation(() => 1_700_000_000_000);

    useAppStore.setState({
      lang: "hu",
      connectionPhase: "connected",
      occluded: false,
      activeView: "sound",
      gfxMode: "full",
      playerLevelMeter: false,
    });
    useDspStore.setState({
      stageMode: "analog",
      analogMachine: "vu",
      analogStyles: { ...DEFAULT_ANALOG_STYLES },
      vuRef: DEFAULT_VU_REF_DBFS,
    });
    localStorage.removeItem(STORAGE_VU_REF);
    usePlayerStore.setState({
      media: {
        ...usePlayerStore.getState().media,
        available: true,
        live: false,
        playing: true,
        position: 10,
        positionAtMs: Date.now(),
        duration: 120,
        fmt: { rate: 48000, bits: 24 },
      },
    });
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    vi.restoreAllMocks();
  });

  const emitSpectrum = (m: SpectrumMessage) =>
    act(() => {
      for (const l of listeners) l(m);
    });

  function runFrames(count: number, stepMs = 1000 / 60): number {
    let n = 0;
    while (rafQueue.length > 0 && n < count) {
      const cb = rafQueue.shift()!;
      now += stepMs;
      act(() => cb(now));
      n++;
    }
    return n;
  }

  const q = (sel: string) => container.querySelector(sel);
  const part = (name: string) => q(`[data-part="${name}"]`) as SVGElement | null;

  it("A: VU alapértelmezett megjelenése a Tömör kártya, a „0 VU = −14 dBFS” a forgáspont alatt van, a régi 3 stílus marad", () => {
    expect(DEFAULT_ANALOG_STYLES.vu).toBe("card");
    expect(loadAnalogStyles().vu).toBe("card");
    act(() => root.render(<AnalogStage />));
    runFrames(2);

    expect(q('[data-testid="analog-drawing"]')?.getAttribute("data-look")).toBe("card");
    expect(q('[data-testid="btn-analog-style-card"]')?.getAttribute("aria-pressed")).toBe("true");
    expect(q('[data-testid="btn-analog-style-metal"]')).not.toBeNull();
    expect(q('[data-testid="btn-analog-style-wood"]')).not.toBeNull();
    expect(q('[data-testid="btn-analog-style-line"]')).not.toBeNull();

    // A „0 VU = −14 dBFS” (alapérték) a forgáspont-fedélen van (TOP + H - 46 alatt), a tű mögötte fut
    const footTop = VU_LAYOUT.TOP + VU_LAYOUT.H - 46;
    const tickEl = q(".vu-card-tick-txt") as SVGElement | null;
    const tickPx = Number(/font-size:\s*([\d.]+)px/.exec(tickEl?.getAttribute("style") ?? "")?.[1]);
    expect(tickPx).toBeGreaterThan(0);

    for (const i of [0, 1] as const) {
      const refTxt = part(`vuref${i}`);
      expect(refTxt?.textContent).toBe("0 VU = −14 dBFS");
      expect(Number(refTxt?.getAttribute("y"))).toBeGreaterThan(footTop);

      // A „Csúcs” címke és a csatornanév betűmérete nem nagyobb a skálaszámokénál (makett-arányok)
      const peakLbl = part(`peaklabel${i}`)!;
      const peakStyle = peakLbl.getAttribute("style") ?? "";
      const peakPx = Number(/font-size:\s*([\d.]+)px/.exec(peakStyle)?.[1]);
      expect(peakPx, `peaklabel${i} font-size`).toBeGreaterThan(0);
      expect(peakPx, `peaklabel${i} <= tick`).toBeLessThanOrEqual(tickPx);
      expect(peakStyle).toContain("text-transform: uppercase");
      expect(peakStyle).toContain("letter-spacing");

      const chLbl = part(`chlabel${i}`)!;
      const chPx = Number(/font-size:\s*([\d.]+)px/.exec(chLbl.getAttribute("style") ?? "")?.[1]);
      expect(chPx, `chlabel${i} font-size`).toBeGreaterThan(0);
      expect(chPx, `chlabel${i} <= tick`).toBeLessThanOrEqual(tickPx);
    }

    // Csúcslámpa: szín + szöveg (.is-on) együtt
    emitSpectrum({ type: "spectrum", peak: -0.4, peak_l: -0.4, peak_r: -12, rms_l: -14, rms_r: -22 });
    runFrames(4);
    expect(part("lamp0")?.style.fill).toContain("--vu-lamp-on");
    expect(part("peaklabel0")?.classList.contains("is-on")).toBe(true);
    expect(part("lamp1")?.style.fill).toContain("--vu-lamp-off");
    expect(part("peaklabel1")?.classList.contains("is-on")).toBe(false);
  });

  it("A2: VU-referencia választó: −14 az alap; −18 / −12 átállítja a feliratot, a tűt és a magyarázatot, és megmarad", () => {
    expect(loadVuRef()).toBe(-14);
    act(() => root.render(<AnalogStage />));
    runFrames(2);

    const btn = (r: number) => q(`[data-testid="btn-analog-vuref-${r}"]`) as HTMLButtonElement | null;
    expect(q('[data-testid="analog-vu-ref"]')?.getAttribute("aria-label")).toBe("VU-referencia");
    expect(btn(14)?.getAttribute("aria-pressed")).toBe("true");
    expect(btn(18)?.getAttribute("aria-pressed")).toBe("false");
    expect(btn(12)?.textContent).toBe("−12 dBFS");
    expect(btn(18)?.title).toBe("0 VU = −18 dBFS RMS: ennél hangosabb átlagszintnél a mutató a piros mezőbe lép.");

    // −15 dBFS RMS: −14-nél −1 VU (a piros alatt), −18-nál +3 VU (a skála vége)
    const needleDeg = () => Number(/rotate\(([-\d.]+)/.exec(part("needle0")?.getAttribute("transform") ?? "")?.[1]);
    const settle = () => {
      for (let k = 0; k < 40; k++) {
        emitSpectrum({ type: "spectrum", peak: -9, peak_l: -9, peak_r: -9, rms_l: -15, rms_r: -15 });
        runFrames(2);
      }
    };
    settle();
    const caption = () => q('[data-testid="analog-caption"]')?.textContent ?? "";
    expect(caption()).toContain("0 VU = −14 dBFS RMS");
    expect(caption()).toContain("nem torzítást");
    // D lépés (2026-12-21): a súgó megmondja, hol mér a Csúcs jelző; a küszöb nem változott
    expect(caption()).toContain("A Csúcs jelző a DAC felé küldött jelet nézi");
    expect(caption()).toContain("a rendszer- és a DAC-hangerő előtt");
    expect(caption()).toContain("a fejtér (alapból −1 dB)");
    expect(PEAK_LAMP_DB).toBe(-1);
    expect(needleDeg()).toBeCloseTo(needleAngleDeg(vuFraction(-15, -14)), 0);
    expect(needleDeg()).toBeLessThan(needleAngleDeg(vuToFraction(0)));

    act(() => btn(18)!.dispatchEvent(new MouseEvent("click", { bubbles: true })));
    settle();
    expect(useDspStore.getState().vuRef).toBe(-18);
    expect(localStorage.getItem(STORAGE_VU_REF)).toBe("-18");
    expect(loadVuRef()).toBe(-18);
    expect(btn(18)?.getAttribute("aria-pressed")).toBe("true");
    for (const i of [0, 1] as const) expect(part(`vuref${i}`)?.textContent).toBe("0 VU = −18 dBFS");
    expect(caption()).toContain("0 VU = −18 dBFS RMS");
    expect(needleDeg()).toBeCloseTo(needleAngleDeg(1), 0);

    act(() => btn(12)!.dispatchEvent(new MouseEvent("click", { bubbles: true })));
    settle();
    for (const i of [0, 1] as const) expect(part(`vuref${i}`)?.textContent).toBe("0 VU = −12 dBFS");
    expect(needleDeg()).toBeCloseTo(needleAngleDeg(vuFraction(-15, -12)), 0);

    // a régi stílusokon is a választott érték látszik
    act(() => q('[data-testid="btn-analog-style-metal"]')!.dispatchEvent(new MouseEvent("click", { bubbles: true })));
    runFrames(2);
    expect(part("vuref0")?.textContent).toBe("0 VU = −12 dBFS");

    // hibás tárolt érték: az alapérték
    localStorage.setItem(STORAGE_VU_REF, "-9");
    expect(loadVuRef()).toBe(-14);
    localStorage.setItem(STORAGE_VU_REF, "x");
    expect(loadVuRef()).toBe(-14);
  });

  it("B: LED-sáv 4. gépként működik (szegmensek, csúcstartás, 0 dBFS CLIP, Csúcs törlése, régi motor R20)", () => {
    useDspStore.setState({ analogMachine: "led" });
    act(() => root.render(<AnalogStage />));
    runFrames(2);

    expect(q('[data-testid="btn-analog-machine-led"]')?.getAttribute("aria-pressed")).toBe("true");
    expect(q('[data-testid="btn-analog-style-metal"]')).toBeNull();
    expect(q('[data-testid="btn-analog-led-reset"]')).not.toBeNull();

    // Bal −18 dBFS (13 szegmens), jobb −3 dBFS (26 szegmens); csúcs bal 0,0 dBFS (CLIP!), jobb −0,2 dBFS (NEM CLIP)
    emitSpectrum({ type: "spectrum", peak: 0, peak_l: 0, peak_r: -0.2, rms_l: -18, rms_r: -3 });
    runFrames(4);

    const litCount = (ch: 0 | 1) =>
      [...(part(`ledRms${ch}`)?.children ?? [])].filter((el) => el.getAttribute("opacity") === "1").length;
    expect(litCount(0)).toBe(13);
    expect(litCount(1)).toBe(26);
    expect(part("ledPeak0")?.getAttribute("opacity")).toBe("1");
    expect(part("ledClipText0")?.textContent).toBe("TÚLVEZ.");
    expect(part("ledClipText0")?.classList.contains("is-on")).toBe(true);
    expect(part("ledClipText1")?.textContent).toBe("RENDBEN");
    expect(part("ledClipText1")?.classList.contains("is-on")).toBe(false);
    expect(q('[data-testid="analog-readout"]')?.textContent).toContain("Túlvezérlés a bal csatornán");

    // „Csúcs törlése” gomb törli a CLIP-et és a csúcstartást (csendben)
    now += 400; // 300 ms csend után
    act(() => {
      q('[data-testid="btn-analog-led-reset"]')?.dispatchEvent(new MouseEvent("click", { bubbles: true }));
    });
    runFrames(4);
    expect(part("ledClipText0")?.textContent).toBe("RENDBEN");
    expect(part("ledPeak0")?.getAttribute("opacity")).toBe("0");

    // Régi motor (perChannel === false): R20 nocap panel
    emitSpectrum({ type: "spectrum", peak: -6 });
    runFrames(4);
    expect(q('[data-testid="analog-panel"]')?.getAttribute("data-panel")).toBe("nocap");
    expect(litCount(0)).toBe(0);
  });

  it("Alacsony grafika (gfxMode === 'low'): a rajzolás ~15 fps-re korlátozódik", () => {
    useAppStore.setState({ gfxMode: "low" });
    useDspStore.setState({ analogMachine: "reel" });
    act(() => root.render(<AnalogStage />));
    runFrames(60); // bemelegítés (pörög a tekercs)

    let prev = part("rot0")?.getAttribute("transform");
    let draws = 0;
    for (let i = 0; i < 60 && rafQueue.length > 0; i++) {
      const cb = rafQueue.shift()!;
      now += 1000 / 60;
      act(() => cb(now));
      const cur = part("rot0")?.getAttribute("transform");
      if (cur !== prev) {
        draws++;
        prev = cur;
      }
    }
    expect(draws).toBeGreaterThanOrEqual(14);
    expect(draws).toBeLessThanOrEqual(16);
  });

  it("C: kompakt szintcsík alapból ki van kapcsolva (0 feliratkozás), bekapcsolva mozog, 0 hex, kikapcsolva leiratkozik", () => {
    act(() => root.render(<PlayerBar />));
    // Alapból kikapcsolva: nem jelenik meg és NEM iratkozik fel
    expect(q('[data-testid="player-level-meter"]')).toBeNull();
    expect(subscribeCalls).toBe(0);
    expect(listeners.size).toBe(0);
    expect(rafQueue.length).toBe(0);

    // Bekapcsolás (Beállítások › Megjelenés kapcsolón át is ellenőrizve)
    const settingsBox = document.createElement("div");
    document.body.appendChild(settingsBox);
    const settingsRoot = createRoot(settingsBox);
    act(() => settingsRoot.render(<GeneralTab readOnly={false} isRemote={false} />));
    const chk = settingsBox.querySelector<HTMLInputElement>('[data-testid="settings-player-level-meter"]');
    expect(chk).not.toBeNull();
    expect(chk?.checked).toBe(false);
    act(() => {
      chk?.click();
    });
    expect(useAppStore.getState().playerLevelMeter).toBe(true);
    expect(localStorage.getItem(STORAGE_PLAYER_LEVEL_METER)).toBe("1");
    act(() => settingsRoot.unmount());
    settingsBox.remove();

    // Most már feliratkozott és megjelent a lejátszósávban
    const meter = q('[data-testid="player-level-meter"]');
    expect(meter).not.toBeNull();
    expect(subscribeCalls).toBe(1);
    expect(listeners.size).toBe(1);

    // Nincs beégetett hex vagy rgb szín a kompakt csík SVG-jében
    const svg = meter!.querySelector("svg")!;
    for (const el of svg.querySelectorAll("*")) {
      for (const attr of ["fill", "stroke", "stop-color", "style"]) {
        const val = el.getAttribute(attr) ?? "";
        expect(val, `<${el.tagName} ${attr}="${val}">`).not.toMatch(/#[0-9a-fA-F]{3,8}\b|rgba?\(|hsla?\(/);
      }
    }

    // Valódi spectrum üzenetre mozog; CLIP csak peak >= 0 esetén
    emitSpectrum({ type: "spectrum", peak: 0, peak_l: 0, peak_r: -0.5, rms_l: -18, rms_r: -36 });
    runFrames(3);
    expect(part("compactRms0")?.getAttribute("transform")).toBe("scale(0.58 1)");
    expect(part("compactPeak0")?.getAttribute("opacity")).toBe("1");
    expect(part("compactClip0")?.style.fill).toContain("--led-clip-bg");
    expect(part("compactClip1")?.style.fill).toContain("--led-off-seg");

    // 300 ms csend + csúcstartás lecsengése után leáll a rAF (0 rAF)
    const ran = runFrames(600, 1000 / 30);
    expect(ran).toBeLessThan(600);
    expect(rafQueue.length).toBe(0);
    expect(part("compactRms0")?.getAttribute("transform")).toBe("scale(1 1)");

    // Régi motor: data-legacy="1"
    emitSpectrum({ type: "spectrum", peak: -5 });
    runFrames(3);
    expect(q('[data-testid="player-level-meter"]')?.getAttribute("data-legacy")).toBe("1");

    // Kikapcsoláskor azonnal eltűnik és leiratkozik
    act(() => useAppStore.getState().setPlayerLevelMeter(false));
    expect(q('[data-testid="player-level-meter"]')).toBeNull();
    expect(listeners.size).toBe(0);
  });
});
