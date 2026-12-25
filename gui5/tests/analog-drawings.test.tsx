import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { armTargetAngle, grooveRadius, needleAngleDeg, reelRadii, REEL, TT, vuToFraction } from "@/analog/analogMath";
import { ANALOG_MACHINES, DRAWN_ANALOG_STYLES, DRAWN_VU_STYLES, stylesForMachine } from "@/analog/analogSettings";
import { useAppStore } from "@/store/appStore";
import { grooveRadii, nabFlangePath, pinchCenter, REEL_LAYOUT, TAPE_Y, TT_LAYOUT, vuLayout } from "@/views/sound/analog/geometry";
import { PHOTO_REEL_PARTS } from "@/views/sound/analog/PhotoReelDrawing";
import { PHOTO_TT_PARTS } from "@/views/sound/analog/PhotoTurntableDrawing";
import { PHOTO_VU_PARTS } from "@/views/sound/analog/PhotoVuDrawing";
import { REEL_ROTATING_PARTS } from "@/views/sound/analog/ReelDrawing";
import { LABEL_ARTIST_MAX, LABEL_TITLE_MAX, TT_ROTATING_PARTS, TT_STATIC_PARTS } from "@/views/sound/analog/TurntableDrawing";
import { VU_FOOT_H, vuMeterViewBox } from "@/views/sound/analog/VuDrawing";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { AnalogStage } from "@/views/sound/AnalogStage";
import type { SpectrumMessage } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

/** A gépenként képkockánként változó részek (a rajz és az AnalogStage közti szerződés). */
const PARTS: Record<string, string[]> = {
  // G4: + a terelőgörgők forgása, a nyomógörgő helye és forgása
  reel: ["pack0", "pack1", "rot0", "rot1", "hub0", "hub1", "tape", "counter", "speedlamp", "roller0", "roller1", "pinch", "pinchrot"],
  tt: ["disc", "strobe", "arm", "runlamp"],
  vu: ["needle0", "needle1", "lamp0", "lamp1"],
  led: ["ledRms0", "ledRms1", "ledPeak0", "ledPeak1", "ledClip0", "ledClip1", "ledClipText0", "ledClipText1"],
};

describe("Analóg fül (V1c): a három gép rajza három stílusban, hozzáférhetőség, R20-állapotok", () => {
  let container: HTMLDivElement;
  let root: Root;
  let spectrumListener: ((m: SpectrumMessage) => void) | null;
  let rafQueue: Array<FrameRequestCallback>;
  let now: number;
  let wall: number;
  let reduced: boolean;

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
    spectrumListener = null;
    rafQueue = [];
    now = 10_000;
    reduced = false;
    vi.spyOn(wsSession, "subscribeSpectrum").mockImplementation((l) => {
      spectrumListener = l;
      return () => {
        spectrumListener = null;
      };
    });
    vi.spyOn(wsSession, "sendEngineMessage").mockReturnValue(true);
    vi.spyOn(window, "requestAnimationFrame").mockImplementation((cb) => {
      rafQueue.push(cb);
      return rafQueue.length;
    });
    vi.spyOn(window, "cancelAnimationFrame").mockImplementation(() => {});
    vi.spyOn(performance, "now").mockImplementation(() => now);
    // Álfalióra: a pozíció-interpoláció Date.now()-t olvas; valódi órával a gép terhelése elcsúsztatná.
    wall = 1_700_000_000_000;
    vi.spyOn(Date, "now").mockImplementation(() => wall);
    Object.defineProperty(window, "matchMedia", {
      configurable: true,
      value: (q: string) => ({
        matches: q.includes("reduced-motion") ? reduced : false,
        media: q,
        addEventListener: () => {},
        removeEventListener: () => {},
      }),
    });
    useAppStore.setState({ lang: "hu", connectionPhase: "connected", occluded: false, activeView: "sound", gfxMode: "full" });
    useDspStore.setState({
      stageMode: "analog",
      analogMachine: "reel",
      analogStyles: { reel: "metal", tt: "metal", vu: "metal", led: "card" },
      vuRef: -14,
    });
    setMedia({ available: true, live: false, playing: true, position: 30, duration: 100, fmt: { rate: 48000, bits: 16 } });
    usePlayerStore.setState({ mediaArtUrl: null });
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    vi.restoreAllMocks();
    delete (window as unknown as { matchMedia?: unknown }).matchMedia;
  });

  function setMedia(p: Partial<ReturnType<typeof usePlayerStore.getState>["media"]>) {
    act(() =>
      usePlayerStore.setState({
        media: { ...usePlayerStore.getState().media, title: "", artist: "", artId: "", positionAtMs: Date.now(), ...p },
      })
    );
  }

  function runFrames(maxFrames: number): number {
    let n = 0;
    while (rafQueue.length > 0 && n < maxFrames) {
      const cb = rafQueue.shift()!;
      now += 1000 / 60;
      act(() => cb(now));
      n++;
    }
    return n;
  }

  const q = (sel: string) => container.querySelector(sel);
  const part = (name: string) => q(`[data-testid="analog-drawing"] [data-part="${name}"]`) as SVGElement | null;
  const rotation = (name: string) => Number(/rotate\(([-\d.]+)/.exec(part(name)?.getAttribute("transform") ?? "")?.[1]);
  const click = (id: string) => act(() => q(`[data-testid="${id}"]`)?.dispatchEvent(new MouseEvent("click", { bubbles: true })));

  it("minden gép × stílus változat kirajzolódik a képkockánként változó részekkel; az azonosítók egyediek és feloldhatók", () => {
    act(() => root.render(<AnalogStage />));
    for (const m of ANALOG_MACHINES) {
      click(`btn-analog-machine-${m}`);
      const styleList = stylesForMachine(m);
      const loops = styleList.length > 0 ? styleList : (["card"] as const);
      for (const s of loops) {
        if (styleList.length > 0) click(`btn-analog-style-${s}`);
        runFrames(2);
        const drawing = q('[data-testid="analog-drawing"]')!;
        expect(drawing.getAttribute("data-machine")).toBe(m);
        expect(drawing.getAttribute("data-look")).toBe(s);
        // G3: a VU Fém / Fa / Vonalas mérőpárja két SVG (mérőnként egy), a többi rajz egy;
        // F6: a „Fotó – élő” VU ablakonként egy vetített SVG és egy közös a lámpáknak és a feliratoknak
        const svgs = [...drawing.querySelectorAll("svg")];
        expect(svgs.length, `${m}/${s}: SVG-k száma`).toBe(m === "vu" && s === "photo" ? 3 : m === "vu" && s !== "card" ? 2 : 1);
        for (const svg of svgs) expect(svg.getAttribute("aria-hidden")).toBe("true");
        // F4/F5/F6: a „Fotó – élő” rajzok saját képkocka-részei (3D-síkok, szalag, számláló; címke, kar; tűk, lámpák)
        const partList: readonly string[] =
          s === "photo" ? (m === "vu" ? PHOTO_VU_PARTS : m === "tt" ? PHOTO_TT_PARTS : PHOTO_REEL_PARTS) : PARTS[m]!;
        for (const p of partList) expect(part(p), `${m}/${s}: ${p}`).not.toBeNull();
        // az azonosítók az egész dokumentumban egyediek (a két SVG egy lapon van)
        const ids = [...drawing.querySelectorAll("[id]")].map((e) => e.id);
        expect(new Set(ids).size, `${m}/${s}: egyedi id-k`).toBe(ids.length);
        for (const svg of svgs) {
          const refs = [...svg.outerHTML.matchAll(/url\(#([^)"]+)\)/g)].map((x) => x[1]!);
          // a Fém, Fa és VU Tömör kártya színátmenetekből áll; a Vonalas és a LED-sáv direkt tématokenekből
          // (a „Fotó – élő” rajzát a fotó adja: az SVG-je csak a szalag és a számláló, egy derengéssel)
          if (s !== "line" && s !== "photo" && m !== "led") expect(refs.length, `${m}/${s}: url(#…) hivatkozások`).toBeGreaterThan(3);
          // egy SVG csak a saját defs-ére hivatkozik
          const own = [...svg.querySelectorAll("[id]")].map((e) => e.id);
          for (const r of refs) expect(own, `${m}/${s}: url(#${r})`).toContain(r);
        }
        // a helyőrző és a régi kulcs eltűnt
        expect(container.textContent).not.toContain("Egyszerűsített előnézet");
      }
    }
  });

  it("a rajz színei a téma tokenjeiből jönnek: nincs beégetett hex- vagy rgb-szín", () => {
    act(() => root.render(<AnalogStage />));
    for (const m of ANALOG_MACHINES) {
      click(`btn-analog-machine-${m}`);
      const styleList = stylesForMachine(m);
      const loops = styleList.length > 0 ? styleList : (["card"] as const);
      for (const s of loops) {
        if (styleList.length > 0) click(`btn-analog-style-${s}`);
        const svgs = [...container.querySelectorAll('[data-testid="analog-drawing"] svg')];
        expect(svgs.length).toBeGreaterThan(0);
        for (const svg of svgs) {
          for (const el of svg.querySelectorAll("*")) {
            for (const attr of ["fill", "stroke", "stop-color", "style"]) {
              const val = el.getAttribute(attr) ?? "";
              expect(val, `${m}/${s} <${el.tagName} ${attr}="${val}">`).not.toMatch(/#[0-9a-fA-F]{3,8}\b|rgba?\(|hsla?\(/);
            }
          }
          // a változók legalább a kitöltésekben megjelennek (a stílus tényleg a tokenekből jön)
          expect(svg.outerHTML).toMatch(/var\(--(an-|vu-|led-|surface-|ink|border-strong|danger|accent-text)/);
        }
      }
    }
  });

  it("orsós magnó: a tekercsek sugara, a szalag útja és a számláló a pozíciót követi", () => {
    act(() => root.render(<AnalogStage />));
    runFrames(3);
    const { r1, r2 } = reelRadii(0.3);
    expect(Number(part("pack0")?.getAttribute("r"))).toBeCloseTo(r1, 0);
    expect(Number(part("pack1")?.getAttribute("r"))).toBeCloseTo(r2, 0);
    expect(part("counter")?.textContent).toBe("0:30");
    const tape30 = part("tape")?.getAttribute("d");
    setMedia({ position: 90 });
    runFrames(20); // a számkijelzés legfeljebb 4/s frissül
    expect(Number(part("pack0")?.getAttribute("r"))).toBeCloseTo(reelRadii(0.9).r1, 0);
    expect(part("tape")?.getAttribute("d")).not.toBe(tape30);
    expect(q('[data-testid="analog-readout"]')?.textContent).toBe("Pozíció 1:30 / 1:40");
    // forog: a két orsó elfordul (ω = v / r: a kisebb tekercs gyorsabban)
    const a0 = rotation("rot0");
    const a1 = rotation("rot1");
    runFrames(30);
    const d0 = (a0 - rotation("rot0") + 360) % 360;
    const d1 = (a1 - rotation("rot1") + 360) % 360;
    expect(d0).toBeGreaterThan(1);
    expect(d0).toBeGreaterThan(d1); // a bal tekercs (p = 0,9) a kisebb
    expect(Number(part("pack0")?.getAttribute("r"))).toBeLessThan((REEL.R0 + REEL.RMAX) / 2);
    expect(part("speedlamp")?.getAttribute("style")).toContain("--an-lamp)");
  });

  it("30 kocka/s-os korlát: 60 Hz-es rAF mellett csak minden második kocka rajzol, 30 Hz-en mind; a forgás sebessége ugyanaz", () => {
    act(() => root.render(<AnalogStage />));
    runFrames(120); // a forgás felpörög (0,35 s-os időállandó)
    const drive = (stepMs: number, frames: number) => {
      const start = rotation("rot0");
      let prev = start;
      let draws = 0;
      for (let n = 0; n < frames && rafQueue.length > 0; n++) {
        const cb = rafQueue.shift()!;
        now += stepMs;
        act(() => cb(now));
        const cur = rotation("rot0");
        if (cur !== prev) draws++;
        prev = cur;
      }
      return { draws, deg: (start - prev + 360) % 360 };
    };
    const at60 = drive(1000 / 60, 60); // 1 s
    expect(at60.draws).toBeGreaterThanOrEqual(29);
    expect(at60.draws).toBeLessThanOrEqual(31);
    const at30 = drive(1000 / 30, 30); // 1 s
    expect(at30.draws).toBeGreaterThanOrEqual(29);
    // időalapú mozgás: 1 s alatt (a lépésköz miatti kis eltéréssel) ugyanannyit fordul, bármilyen ütemben jön a rAF
    expect(at60.deg).toBeGreaterThan(30);
    expect(Math.abs(at30.deg - at60.deg)).toBeLessThan(0.05 * at60.deg);
    // a hurok közben is fut (kihagyott kockánál is kér újat), és nem áll le
    expect(rafQueue.length).toBe(1);
  });

  it("a pozíció két status között a falióra szerint lép tovább (a playerStore időbélyege Date.now alapú)", () => {
    setMedia({ position: 30 }); // positionAtMs = wall (álfalióra a beforeEach-ből)
    act(() => root.render(<AnalogStage />));
    runFrames(20);
    expect(part("counter")?.textContent).toBe("0:30");
    wall += 2_500; // 2,5 s múlva, új status nélkül
    runFrames(20);
    expect(part("counter")?.textContent).toBe("0:32");
    expect(q('[data-testid="analog-readout"]')?.textContent).toBe("Pozíció 0:32 / 1:40");
  });

  it("lemezjátszó: a kar a pozíció szerinti szögben, a tányér forog; a címkén a cím, borítóval a borító", () => {
    useDspStore.setState({ analogMachine: "tt" });
    setMedia({ title: "Minta cím", artist: "Minta előadó" });
    act(() => root.render(<AnalogStage />));
    runFrames(120);
    expect(rotation("arm")).toBeCloseTo(armTargetAngle("playing", 0.3), 0);
    const p0 = rotation("disc");
    runFrames(15);
    expect(rotation("disc")).not.toBe(p0);
    expect(rotation("strobe")).toBe(rotation("disc"));
    expect(part("labeltext")?.textContent).toContain("Minta cím");
    expect(q('[data-testid="analog-drawing"] image')).toBeNull();
    act(() => usePlayerStore.setState({ mediaArtUrl: "data:image/png;base64,AAAA" }));
    expect(q('[data-testid="analog-drawing"] image')?.getAttribute("href")).toBe("data:image/png;base64,AAAA");
    expect(part("labeltext")).toBeNull();
    expect(part("runlamp")?.getAttribute("style")).toContain("--an-lamp)");
    // megállás után a kar a támaszra megy, a fény kialszik
    setMedia({ available: false, playing: false, duration: 0, fmt: null });
    runFrames(600);
    expect(rotation("arm")).toBeCloseTo(armTargetAngle("stopped", null), 0);
    expect(part("runlamp")?.getAttribute("style")).toContain("--an-lamp-off)");
  });

  it("lemezjátszó (G6): a túl széles címkeszöveget a gyűrűn belülre nyomja, a keskenyet a természetes szélességén hagyja", () => {
    // a jsdom nem mér szöveget: a mért szélességet a szöveg hosszából adjuk (karakterenként 6 egység)
    const proto = SVGElement.prototype as unknown as { getComputedTextLength?: () => number };
    const had = Object.prototype.hasOwnProperty.call(proto, "getComputedTextLength");
    const prev = proto.getComputedTextLength;
    proto.getComputedTextLength = function (this: SVGElement) {
      return (this.textContent ?? "").length * 6;
    };
    try {
      useDspStore.setState({ analogMachine: "tt" });
      // a cím 16 karakterre rövidül (16 × 6 = 96 > LABEL_TITLE_MAX), az előadó rövid (3 × 6 = 18)
      setMedia({ title: "ŐSZÖMÖLCSÖMŰÁGYÁBAN ÉJJEL", artist: "Ady" });
      act(() => root.render(<AnalogStage />));
      runFrames(5);
      const [title, artist] = Array.from(part("labeltext")?.querySelectorAll("text") ?? []);
      expect(title?.textContent).toBe("ŐSZÖMÖLCSÖMŰÁGY…");
      expect(Number(title?.getAttribute("textLength"))).toBe(LABEL_TITLE_MAX);
      expect(title?.getAttribute("lengthAdjust")).toBe("spacingAndGlyphs");
      expect(artist?.hasAttribute("textLength")).toBe(false);
      // a gyűrű (r = 49) húrján belül: a felső betűszélnél (cy − 30) is ráhagyással
      expect(LABEL_TITLE_MAX).toBeLessThan(2 * Math.sqrt(49 * 49 - 30 * 30));
      expect(LABEL_ARTIST_MAX).toBeLessThan(2 * Math.sqrt(49 * 49 - 27 * 27));
      // rövidebb címre váltva a korábbi összenyomás lekerül
      setMedia({ title: "Ősz", artist: "Ady" });
      runFrames(5);
      const t2 = part("labeltext")?.querySelector("text");
      expect(t2?.textContent).toBe("Ősz");
      expect(t2?.hasAttribute("textLength")).toBe(false);
    } finally {
      if (had) proto.getComputedTextLength = prev;
      else delete proto.getComputedTextLength;
    }
  });

  it.each([0, 50, 100])("lemezjátszó (G2): %s mp-nél (0 / 0,5 / 1) a kirajzolt tű egy kirajzolt barázdán áll (±1 egység)", (pos) => {
    useDspStore.setState({ analogMachine: "tt" });
    setMedia({ position: pos });
    act(() => root.render(<AnalogStage />));
    runFrames(240); // a kar beáll
    const m = /translate\(([-\d.]+) ([-\d.]+)\) rotate\(([-\d.]+)\)/.exec(part("arm")?.getAttribute("transform") ?? "");
    expect(m).not.toBeNull();
    const [px, py, a] = [Number(m![1]), Number(m![2]), (Number(m![3]) * Math.PI) / 180];
    // a tű a kar koordinátarendszerében: translate(L 0) rotate(−22), majd (cx, cy)
    const stylus = part("stylus")!;
    const head = /translate\(([-\d.]+) ([-\d.]+)\) rotate\(([-\d.]+)\)/.exec(stylus.parentElement?.getAttribute("transform") ?? "")!;
    const hb = (Number(head[3]) * Math.PI) / 180;
    const sx0 = Number(stylus.getAttribute("cx") ?? 0);
    const sy0 = Number(stylus.getAttribute("cy") ?? 0);
    const lx = Number(head[1]) + sx0 * Math.cos(hb) - sy0 * Math.sin(hb);
    const ly = Number(head[2]) + sx0 * Math.sin(hb) + sy0 * Math.cos(hb);
    const x = px + lx * Math.cos(a) - ly * Math.sin(a);
    const y = py + lx * Math.sin(a) + ly * Math.cos(a);
    const r = Math.hypot(x - TT.C[0], y - TT.C[1]);
    expect(Math.abs(r - grooveRadius(pos / 100)), `r = ${r}`).toBeLessThanOrEqual(1);
    expect(Math.min(...grooveRadii().map((g) => Math.abs(g - r)))).toBeLessThanOrEqual(1);
    expect(r).toBeGreaterThan(TT_LAYOUT.LABEL);
    expect(r).toBeLessThan(TT_LAYOUT.RECORD);
  });

  it("orsós magnó (G2): a szalag első és utolsó pontja a két tekercs körén van (érintőpont)", () => {
    for (const pos of [5, 30, 73, 95]) {
      setMedia({ position: pos });
      act(() => root.render(<AnalogStage />));
      runFrames(3);
      const d = part("tape")?.getAttribute("d") ?? "";
      const nums = (s: string) => s.trim().split(/[\s,]+/).map(Number);
      const first = nums(/^M([^LA]+)/.exec(d)![1]!);
      const last = nums(/L([^LA]+)$/.exec(d)![1]!);
      for (const [i, p] of [
        [0, first],
        [1, last],
      ] as const) {
        const pack = part(`pack${i}`)!;
        const cx = Number(pack.getAttribute("cx"));
        const cy = Number(pack.getAttribute("cy"));
        const r = Number(pack.getAttribute("r"));
        expect(Math.abs(Math.hypot(p[0]! - cx, p[1]! - cy) - r), `${pos} mp, tekercs ${i}`).toBeLessThanOrEqual(0.5);
      }
    }
  });

  it("orsós magnó (G4): a számláló pozíció nélkül „–:––”, órás hossznál „ó:pp:mm” (a formatClock a rajzban)", () => {
    // élő forrás: nincs pozíció
    setMedia({ live: true, position: 0, duration: 0 });
    act(() => root.render(<AnalogStage />));
    runFrames(5);
    expect(part("counter")?.textContent).toBe("–:––");
    // órás felvétel: 1 óra 2 perc 3 mp
    setMedia({ live: false, position: 3723, duration: 7200 });
    runFrames(20);
    expect(part("counter")?.textContent).toBe("1:02:03");
    expect(q('[data-testid="analog-readout"]')?.textContent).toBe("Pozíció 1:02:03 / 2:00:00");
    // a számláló minden stílusban ugyanaz az elem, a valódi pozícióval
    for (const s of ["wood", "line", "metal"] as const) {
      click(`btn-analog-style-${s}`);
      runFrames(20);
      expect(part("counter")?.textContent, s).toBe("1:02:03");
    }
  });

  it("orsós magnó (G4): forgó csoportban nincs mask és filter; a perem kivágása evenodd útvonal (mindhárom stílusban)", () => {
    act(() => root.render(<AnalogStage />));
    for (const s of DRAWN_ANALOG_STYLES) {
      click(`btn-analog-style-${s}`);
      runFrames(3);
      const drawing = q('[data-testid="analog-drawing"]')!;
      // a rajzban egyáltalán nincs maszk és szűrő
      expect(drawing.querySelectorAll("mask, filter").length, s).toBe(0);
      for (const name of REEL_ROTATING_PARTS) {
        const g = part(name)!;
        expect(g, `${s}: ${name}`).not.toBeNull();
        expect(g.getAttribute("transform"), `${s}: ${name} forog`).toMatch(/^rotate\(/);
        for (const el of [g, ...g.querySelectorAll("*")]) {
          for (const a of ["mask", "filter"]) {
            expect(el.hasAttribute(a), `${s}: ${name} <${el.tagName} ${a}>`).toBe(false);
            expect(el.getAttribute("style") ?? "", `${s}: ${name} <${el.tagName}> style`).not.toMatch(new RegExp(`${a}\\s*:`));
          }
        }
      }
      // a perem: egy útvonal, a külső kör + 3 kivágás, evenodd kitöltéssel
      for (const i of [0, 1] as const) {
        const flange = part(`rot${i}`)!.querySelector("path")!;
        expect(flange.getAttribute("fill-rule"), `${s}: perem ${i}`).toBe("evenodd");
        expect(flange.getAttribute("d")?.match(/M/g)?.length, `${s}: perem ${i} részútvonalai`).toBe(4);
        expect(flange.getAttribute("d")).toBe(nabFlangePath(...REEL_LAYOUT.C[i]));
      }
      // a díszítés (árnyék, fény, csiszolás) Alacsony grafikán rejthető; a Vonalas lapos
      const fx = drawing.querySelectorAll(".an-fx");
      if (s === "line") expect(fx.length, "Vonalas: nincs díszítő réteg").toBe(0);
      else expect(fx.length, s).toBeGreaterThanOrEqual(10);
      // a gravírozásban nincs valótlan funkció vagy állítás (a terv 7. pontja)
      expect(drawing.textContent ?? "", s).not.toMatch(/DIRECT|SUPPLY|TAKE-UP|STEREO|IPS|NAB|START|STOP|COUNTER/i);
      expect(drawing.textContent ?? "", s).toContain("AQULIFY");
    }
  });

  it("orsós magnó (G4): a nyomógörgő lejátszáskor a tengelyhez szorul, szünetben elválik; a görgők csak lejátszáskor forognak (DOM)", () => {
    const { CAPSTAN, CAPSTAN_R, PINCH_R, PINCH_GAP } = REEL_LAYOUT;
    const pinchAt = () => {
      const m = /translate\(([-\d.]+) ([-\d.]+)\)/.exec(part("pinch")?.getAttribute("transform") ?? "");
      expect(m).not.toBeNull();
      return [Number(m![1]), Number(m![2])] as const;
    };
    const gap = () => Math.hypot(pinchAt()[0] - CAPSTAN[0], pinchAt()[1] - CAPSTAN[1]) - (CAPSTAN_R + PINCH_R);
    act(() => root.render(<AnalogStage />));
    runFrames(60);
    // szól: a görgő a tengelyen (érintik egymást, köztük fut a szalag)
    expect(pinchAt()).toEqual(pinchCenter(1));
    expect(Math.abs(gap()), `rés lejátszáskor: ${gap()}`).toBeLessThanOrEqual(0.05);
    expect(pinchAt()[1] - PINCH_R).toBeCloseTo(TAPE_Y, 1);
    // a görgők forognak: a terelőgörgő és a nyomógörgő jele elfordul
    const r0 = rotation("roller0");
    const p0 = rotation("pinchrot");
    runFrames(10);
    expect(rotation("roller0")).not.toBe(r0);
    expect(rotation("roller1")).toBe(rotation("roller0"));
    expect(rotation("pinchrot")).not.toBe(p0);
    // szünet: a görgő elválik a tengelytől, a forgás megáll
    setMedia({ playing: false });
    runFrames(200);
    expect(pinchAt()).toEqual(pinchCenter(0));
    expect(gap(), `rés szünetben: ${gap()}`).toBeCloseTo(PINCH_GAP, 1);
    const r1 = rotation("roller0");
    runFrames(10);
    expect(rotation("roller0")).toBe(r1);
    // újra lejátszás: visszaszorul
    setMedia({ playing: true });
    runFrames(30);
    expect(pinchAt()).toEqual(pinchCenter(1));
  });

  it("kevesebb mozgás: lejátszás közben sem forog a tányér, a kar azonnal a helyén", () => {
    reduced = true;
    useDspStore.setState({ analogMachine: "tt" });
    act(() => root.render(<AnalogStage />));
    runFrames(30);
    expect(rotation("disc")).toBe(0);
    // G5: a stroboszkóp-pöttyök sem forognak
    expect(rotation("strobe")).toBe(0);
    runFrames(30);
    expect(rotation("disc")).toBe(0);
    expect(rotation("strobe")).toBe(0);
    expect(rotation("arm")).toBeCloseTo(armTargetAngle("playing", 0.3), 0);
    expect(q('[data-testid="analog-caption"]')?.textContent).toContain("Kevesebb mozgás");
  });

  it("lemezjátszó (G5): csak a címke és a pöttyök forognak; a lemez, a barázdák és a fénycsík áll; forgó csoportban nincs mask és filter (mindhárom stílusban)", () => {
    useDspStore.setState({ analogMachine: "tt" });
    act(() => root.render(<AnalogStage />));
    for (const s of DRAWN_ANALOG_STYLES) {
      click(`btn-analog-style-${s}`);
      runFrames(60);
      const drawing = q('[data-testid="analog-drawing"]')!;
      const svg = drawing.querySelector("svg")!;
      expect(drawing.querySelectorAll("mask, filter").length, s).toBe(0);
      // a forgó csoportok: a tányérszöggel forognak (disc, strobe) vagy a karszöggel (arm)
      for (const name of TT_ROTATING_PARTS) {
        const g = part(name)!;
        expect(g, `${s}: ${name}`).not.toBeNull();
        expect(g.getAttribute("transform"), `${s}: ${name}`).toMatch(name === "arm" ? /^translate\(.+\) rotate\(/ : /^rotate\(/);
        for (const el of [g, ...g.querySelectorAll("*")]) {
          for (const a of ["mask", "filter"]) {
            expect(el.hasAttribute(a), `${s}: ${name} <${el.tagName} ${a}>`).toBe(false);
            expect(el.getAttribute("style") ?? "", `${s}: ${name} <${el.tagName}> style`).not.toMatch(new RegExp(`${a}\\s*:`));
          }
        }
      }
      // az álló részek: sem ők, sem az őseik nem kapnak transzformációt, és nem a forgó csoportban vannak
      const statics = TT_STATIC_PARTS.filter((n) => s !== "line" || n !== "sheen");
      for (const name of statics) {
        const el = part(name)!;
        expect(el, `${s}: ${name}`).not.toBeNull();
        for (let a: Element | null = el; a && a !== svg; a = a.parentElement) {
          expect(a.hasAttribute("transform"), `${s}: ${name} <${a.tagName}> transform`).toBe(false);
        }
        for (const r of TT_ROTATING_PARTS) expect(part(r)!.contains(el), `${s}: ${name} ⊄ ${r}`).toBe(false);
      }
      // a barázdák mind kirajzolódnak (a lemez elejétől a végéig), és a kirajzolt kör a forgatás után is ugyanott van
      const grooves = [...part("grooves")!.querySelectorAll("circle")].map((c) => Number(c.getAttribute("r")));
      for (const r of grooveRadii()) expect(grooves, `${s}: barázda ${r}`).toContain(r);
      const before = part("grooves")!.outerHTML;
      const d0 = rotation("disc");
      runFrames(15);
      expect(rotation("disc"), s).not.toBe(d0);
      expect(rotation("strobe")).toBe(rotation("disc"));
      expect(part("grooves")!.outerHTML).toBe(before);
      // díszítés (árnyék, fénycsík, csiszolás): .an-fx, Alacsony grafikán rejtett; a Vonalas lapos
      const fx = drawing.querySelectorAll(".an-fx");
      if (s === "line") {
        expect(fx.length, "Vonalas: nincs díszítő réteg").toBe(0);
        expect(part("sheen")).toBeNull();
      } else {
        expect(fx.length, s).toBeGreaterThanOrEqual(8);
        expect(part("sheen")!.classList.contains("an-fx")).toBe(true);
        const hair = svg.querySelector(`[fill$="hair)"]`);
        expect(hair?.classList.contains("an-fx"), `${s}: csiszolás`).toBe(true);
      }
    }
  });

  it("lemezjátszó (G5): a címkén a borító, illetve a cím és az előadó; „AQULIFY” csak adat nélkül", () => {
    useDspStore.setState({ analogMachine: "tt" });
    // nincs adat: a címkén a saját név
    setMedia({ title: "", artist: "" });
    act(() => root.render(<AnalogStage />));
    runFrames(3);
    const disc = () => part("disc")!;
    for (const s of ["metal", "wood", "line"] as const) {
      click(`btn-analog-style-${s}`);
      expect(part("labelbrand")?.textContent, s).toBe("AQULIFY");
      expect(disc().contains(part("labelbrand")), s).toBe(true);
      expect(part("labeltext"), s).toBeNull();
      expect(part("art"), s).toBeNull();
    }
    // cím és előadó: a címkén a valódi adat, a név nincs
    setMedia({ title: "Minta cím", artist: "Minta előadó" });
    runFrames(3);
    expect(part("labeltext")?.textContent).toBe("Minta címMinta előadó");
    expect(disc().contains(part("labeltext"))).toBe(true);
    expect(part("labelbrand")).toBeNull();
    expect(q('[data-testid="analog-drawing"] svg')?.textContent).not.toContain("AQULIFY");
    // csak előadó: akkor is az adat, nem a név
    setMedia({ title: "", artist: "Csak előadó" });
    runFrames(3);
    expect(part("labeltext")?.textContent).toContain("Csak előadó");
    expect(part("labelbrand")).toBeNull();
    // hosszú cím: rövidítve
    setMedia({ title: "Nagyon hosszú cím, ami nem fér el a címkén", artist: "" });
    runFrames(3);
    expect(part("labeltext")?.querySelector("text")?.textContent).toBe("Nagyon hosszú c…");
    // borító: a címkén a borító (körre vágva, a lemezzel forog), a szöveg és a név nincs
    setMedia({ title: "Minta cím", artist: "Minta előadó" });
    act(() => usePlayerStore.setState({ mediaArtUrl: "data:image/png;base64,AAAA" }));
    const art = part("art")!;
    expect(art.getAttribute("href")).toBe("data:image/png;base64,AAAA");
    expect(disc().contains(art)).toBe(true);
    const clip = /url\(#([^)]+)\)/.exec(art.getAttribute("clip-path") ?? "")![1]!;
    const clipCircle = container.querySelector(`[id="${clip}"] circle`)!;
    expect(Number(clipCircle.getAttribute("r"))).toBeLessThanOrEqual(TT_LAYOUT.LABEL);
    expect(Number(clipCircle.getAttribute("cx"))).toBe(TT.C[0]);
    expect(part("labeltext")).toBeNull();
    expect(part("labelbrand")).toBeNull();
    // megállás: nincs adat, újra a név
    act(() => usePlayerStore.setState({ mediaArtUrl: null }));
    setMedia({ available: false, playing: false, duration: 0, fmt: null, title: "", artist: "" });
    runFrames(3);
    expect(part("labelbrand")?.textContent).toBe("AQULIFY");
  });

  it("lemezjátszó (G5): nincs valótlan funkciót sugalló felirat (oldal, súly, hajtás, anti-skate, strobe, 45, gomb)", () => {
    useDspStore.setState({ analogMachine: "tt" });
    setMedia({ title: "", artist: "" });
    act(() => root.render(<AnalogStage />));
    for (const lang of ["hu", "en"] as const) {
      act(() => useAppStore.setState({ lang }));
      for (const s of ["metal", "wood", "line"] as const) {
        click(`btn-analog-style-${s}`);
        runFrames(2);
        const svg = q('[data-testid="analog-drawing"] svg')!;
        const txt = svg.textContent ?? "";
        expect(txt, `${lang}/${s}`).not.toMatch(
          /SIDE|180\s*G|DIRECT|DRIVE|ANTI|SKATE|STROBE|STEREO|START|STOP|LÁTVÁNY|BARÁZDA|\b45\b|ANSI|IEC|WCAG|CALIBRATED/i
        );
        // a gravírozás csak a fordulatszám (és adat nélkül a címkén a saját név)
        const texts = [...svg.querySelectorAll("text")].map((t) => t.textContent);
        expect(texts, `${lang}/${s}`).toEqual(["AQULIFY", lang === "hu" ? "33⅓ ford./perc" : "33⅓ rpm"]);
        // gomb, link vagy fókuszálható elem nincs a rajzon
        expect(svg.querySelectorAll("a, button, [tabindex], [role=button]").length).toBe(0);
      }
    }
    // a forrásban sincs más termék neve vagy igazolatlan szabványállítás
    const src = fs.readFileSync(path.resolve(process.cwd(), "src/views/sound/analog/TurntableDrawing.tsx"), "utf8");
    // (a STROBE_R állandónév nem felirat, ezért a szóhatár)
    expect(src).not.toMatch(/Gemini|\bANSI\b|\bIEC\b|WCAG|Calibrated|DIRECT DRIVE|180G|SIDE A|ANTI-SKATE|\bSTROBE\b/);
    expect(src).toContain("A rajz a tulajdonos 2026-12-15-i grafikai terve alapján.");
  });

  it("VU: a csúcsfény a csatornán világít, és a számkijelzés szövegben is kimondja", () => {
    useDspStore.setState({ analogMachine: "vu" });
    act(() => root.render(<AnalogStage />));
    act(() => spectrumListener?.({ type: "spectrum", peak: -0.5, peak_l: -0.5, peak_r: -12, rms_l: -10, rms_r: -20 }));
    runFrames(3);
    // G3: a Fém (és a Fa) borostyán műszerén a saját lámpaszín; korábban --danger / --an-lamp-off
    expect(part("lamp0")?.getAttribute("style")).toContain("--an-amber-peak-on");
    expect(part("lamp1")?.getAttribute("style")).toContain("--an-amber-peak-off");
    expect(q('[data-testid="analog-readout"]')?.textContent).toBe(
      "Bal −10,0 dBFS RMS · Jobb −20,0 dBFS RMS · Csúcs a bal csatornán"
    );
    // a Vonalas a téma színeit használja (változatlan)
    click("btn-analog-style-line");
    act(() => spectrumListener?.({ type: "spectrum", peak: -12, peak_l: -12, peak_r: -0.5, rms_l: -10, rms_r: -20 }));
    runFrames(3);
    expect(part("lamp0")?.getAttribute("style")).toContain("--danger"); // a bal csúcs még tart (1,5 s)
    expect(part("lamp1")?.getAttribute("style")).toContain("--danger");
    now += 2000;
    act(() => spectrumListener?.({ type: "spectrum", peak: -12, peak_l: -12, peak_r: -12, rms_l: -10, rms_r: -20 }));
    runFrames(3);
    expect(part("lamp0")?.getAttribute("style")).toContain("--an-lamp-off");
    expect(part("lamp1")?.getAttribute("style")).toContain("--an-lamp-off");
  });

  it("VU: a csúcslámpa és a „Csúcs” felirat mindhárom stílusban a saját mérőablakán belül marad (telefonszélességen sem lóg ki)", () => {
    useDspStore.setState({ analogMachine: "vu" });
    act(() => root.render(<AnalogStage />));
    for (const lang of ["hu", "en"] as const) {
      act(() => useAppStore.setState({ lang }));
      for (const s of DRAWN_ANALOG_STYLES) {
        click(`btn-analog-style-${s}`);
        const lay = vuLayout(s);
        for (const i of [0, 1] as const) {
          const x0 = lay.CX[i] - lay.W / 2;
          const x1 = x0 + lay.W;
          const lamp = part(`lamp${i}`)!;
          const label = part(`peaklabel${i}`)!;
          // a lámpa és a felirat a saját mérője SVG-jében van (a két mérő külön SVG, egymás alatt vagy mellett)
          const svg = lamp.closest("svg")!;
          expect(svg.getAttribute("data-meter"), `${s} lámpa ${i}`).toBe(String(i));
          expect(label.closest("svg")).toBe(svg);
          const [vx, , vw] = (svg.getAttribute("viewBox") ?? "").split(/\s+/).map(Number) as [number, number, number];
          expect(svg.getAttribute("viewBox")).toBe(vuMeterViewBox(i, s));
          const txt = label.textContent ?? "";
          expect(txt, `${lang}/${s}`).toBe(lang === "hu" ? "Csúcs" : "Peak");
          // a lámpa (foglalatával) a jobb szélen, a felirat jobbra igazítva tőle balra
          const cx = Number(lamp.getAttribute("cx"));
          expect(cx + 10, `${lang}/${s} lámpa ${i}`).toBeLessThanOrEqual(x1 - 8);
          expect(cx + 10).toBeLessThan(vx + vw);
          expect(label.getAttribute("text-anchor")).toBe("end");
          const right = Number(label.getAttribute("x"));
          expect(right).toBeLessThan(cx - 10);
          // G3: a betű a skálaszámokéval azonos (a terv és a Tömör kártya aránya); a G3 előtt 36 egység volt a közös,
          // 1060 egységes nézetben, a skálaszámok kétszerese
          const fontPx = Number(/font-size:\s*([\d.]+)px/.exec(label.getAttribute("style") ?? "")?.[1]);
          const num = svg.querySelector('line[data-vu="-20"] + text');
          expect(num?.textContent).toBe("20");
          const numPx = Number(/font-size:\s*([\d.]+)px/.exec(num?.getAttribute("style") ?? "")?.[1]);
          expect(numPx, `${s} skálaszám`).toBeGreaterThan(0);
          expect(fontPx, `${s} „Csúcs” ≤ skálaszám`).toBeLessThanOrEqual(numPx);
          expect(fontPx, `${s} „Csúcs” ≥ 0,9 × skálaszám`).toBeGreaterThanOrEqual(0.9 * numPx);
          expect(fontPx / vw, `${s} betűméret / nézetszélesség`).toBeGreaterThanOrEqual(0.035);
          // a jsdom nem mér szöveget: becslés nagybetűvel és ritkítással (≤ 0,8 em / karakter)
          expect(right - txt.length * 0.8 * fontPx, `${lang}/${s} felirat ${i} bal széle`).toBeGreaterThan(x0 + 8);
        }
      }
    }
  });

  it.each([-14, -18] as const)(
    "VU (G3): 0 VU-nál (RMS = a %s dBFS-es referencia) a tű mind a négy stílusban a „0” skálajelre mutat (DOM-ból mérve)",
    (ref) => {
      useDspStore.setState({ analogMachine: "vu", vuRef: ref });
      act(() => root.render(<AnalogStage />));
      for (const s of DRAWN_VU_STYLES) {
        click(`btn-analog-style-${s}`);
        for (let k = 0; k < 60; k++) {
          act(() => spectrumListener?.({ type: "spectrum", peak: -9, peak_l: -9, peak_r: -9, rms_l: ref, rms_r: ref }));
          runFrames(2);
        }
        for (const i of [0, 1] as const) {
          const tr = /rotate\(([-\d.]+) ([-\d.]+) ([-\d.]+)\)/.exec(part(`needle${i}`)?.getAttribute("transform") ?? "");
          expect(tr, `${s}/${i}`).not.toBeNull();
          const [deg, px, py] = [Number(tr![1]), Number(tr![2]), Number(tr![3])];
          // a „0” skálajel a tűvel azonos SVG-ben (a forgáspontból nézve sugárirányú vonal)
          const svg = part(`needle${i}`)!.closest("svg")!;
          const ticks = [...svg.querySelectorAll("line")].filter((l) => {
            if (l.closest('[data-part^="needle"]')) return false; // a tű saját vonalai nem skálajelek
            const ang = (x: string, y: string) =>
              (Math.atan2(Number(l.getAttribute(x)) - px, py - Number(l.getAttribute(y))) * 180) / Math.PI;
            return Math.abs(ang("x1", "y1") - ang("x2", "y2")) < 0.3 && Math.hypot(Number(l.getAttribute("x2")) - px, Number(l.getAttribute("y2")) - py) > 150;
          });
          const zero = s === "card" ? null : svg.querySelector('line[data-vu="0"]');
          const tickAngle = (l: Element) =>
            (Math.atan2(Number(l.getAttribute("x2")) - px, py - Number(l.getAttribute("y2"))) * 180) / Math.PI;
          if (zero) {
            expect(ticks.includes(zero), `${s}/${i}: a „0” jel sugárirányú skálajel`).toBe(true);
            expect(Math.abs(tickAngle(zero) - deg), `${s}/${i}: tű ${deg}°, „0” jel ${tickAngle(zero).toFixed(2)}°`).toBeLessThanOrEqual(0.5);
          }
          // bármelyik stílusban: a tűhöz legközelebbi sugárirányú skálajel a 0 VU-é (vuToFraction(0) → needleAngleDeg)
          const nearest = Math.min(...ticks.map((l) => Math.abs(tickAngle(l) - deg)));
          expect(nearest, `${s}/${i}`).toBeLessThanOrEqual(0.5);
          expect(Math.abs(deg - needleAngleDeg(vuToFraction(0))), `${s}/${i}`).toBeLessThanOrEqual(0.5);
        }
      }
    }
  );

  it("VU (G3): Fém / Fa / Vonalas mérőnként külön SVG; a „0 VU = …” a forgáspont-takarón, a tű alatt; a díszítés Alacsony grafikán rejthető", () => {
    useDspStore.setState({ analogMachine: "vu" });
    act(() => root.render(<AnalogStage />));
    for (const s of DRAWN_ANALOG_STYLES) {
      click(`btn-analog-style-${s}`);
      runFrames(2);
      const pair = q('[data-testid="analog-vu-pair"]')!;
      expect(pair, s).not.toBeNull();
      expect(pair.className).toBe("aq-vu-host");
      expect(pair.firstElementChild?.className).toBe("aq-vu-grid");
      const lay = vuLayout(s);
      for (const i of [0, 1] as const) {
        const svg = pair.querySelector(`svg[data-meter="${i}"]`)!;
        expect(svg.getAttribute("viewBox")).toBe(vuMeterViewBox(i, s));
        expect(svg.getAttribute("preserveAspectRatio")).toBe("xMidYMid meet");
        // a mérő minden képkockánként változó része a saját SVG-jében
        for (const p of [`needle${i}`, `lamp${i}`, `peaklabel${i}`, `vuref${i}`, `chlabel${i}`]) {
          expect(part(p)?.closest("svg"), `${s}: ${p}`).toBe(svg);
        }
        // a referenciafelirat a takarósávon van, és a sáv a tű UTÁN rajzolódik (eltakarja a tű tövét)
        const ref = part(`vuref${i}`)!;
        const footTop = lay.TOP + lay.H - VU_FOOT_H;
        expect(Number(ref.getAttribute("y"))).toBeGreaterThan(footTop);
        expect(Number(ref.getAttribute("y"))).toBeLessThan(lay.TOP + lay.H);
        const foot = [...svg.querySelectorAll("rect")].find((r) => Number(r.getAttribute("y")) === footTop)!;
        expect(foot, `${s}: takarósáv`).toBeDefined();
        const needle = part(`needle${i}`)!;
        expect(needle.compareDocumentPosition(foot) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
        expect(ref.textContent).toBe("0 VU = −14 dBFS");
        // csatornanév a számlapon
        expect(part(`chlabel${i}`)?.textContent).toBe(i === 0 ? "Bal" : "Jobb");
        // üvegfény, izzófény, keretárnyék, tűárnyék, csiszolás / erezet: mind .an-fx (Alacsony grafikán display: none)
        const fx = svg.querySelectorAll(".an-fx");
        if (s === "line") {
          expect(fx.length, "a Vonalas lapos: nincs díszítő réteg").toBe(0);
        } else {
          expect(fx.length, s).toBeGreaterThanOrEqual(5);
          for (const id of [`glass${i}`, `recess${i}`, `glow${i}`, `bezelfx${i}`]) {
            const user = svg.querySelector(`[fill$="${id})"]`)!;
            expect(user, `${s}: ${id}`).not.toBeNull();
            expect(user.closest(".an-fx"), `${s}: ${id} .an-fx alatt`).not.toBeNull();
          }
          expect(needle.querySelector(".an-fx"), `${s}: tűárnyék`).not.toBeNull();
        }
      }
    }
    // a Tömör kártya változatlanul egyetlen SVG, a mérőpár-rács nélkül
    click("btn-analog-style-card");
    expect(q('[data-testid="analog-vu-pair"]')).toBeNull();
    expect(container.querySelectorAll('[data-testid="analog-drawing"] svg')).toHaveLength(1);
  });

  it("név és bejelentés: a rajz neve a gép, a stílus és az állapot; csak váltáskor jelent be, a pozíció változásakor nem", () => {
    act(() => root.render(<AnalogStage />));
    runFrames(3);
    const drawing = q('[data-testid="analog-drawing"]')!;
    expect(drawing.getAttribute("role")).toBe("img");
    expect(drawing.getAttribute("aria-label")).toBe("Orsós magnó, Fém stílus: szól, 0:30 / 1:40");
    const live = q('[data-testid="analog-announce"]')!;
    expect(live.getAttribute("role")).toBe("status");
    expect(live.textContent).toBe("");

    click("btn-analog-machine-tt");
    click("btn-analog-style-wood");
    runFrames(2);
    expect(live.textContent).toBe("Lemezjátszó, Fa stílus: szól");

    // a pozíció változása nem bejelentés
    setMedia({ position: 60 });
    runFrames(20);
    expect(live.textContent).toBe("Lemezjátszó, Fa stílus: szól");

    // az állapot váltása igen
    setMedia({ playing: false });
    runFrames(5);
    expect(live.textContent).toBe("Saját lejátszó: szünetel");
  });

  it("R20 / R17: nem szól semmi → egy mondat és egy gomb a Zenetárhoz; nincs kapcsolat → az ok, a rajz halványítva", () => {
    setMedia({ available: false, playing: false, duration: 0, fmt: null });
    act(() => root.render(<AnalogStage />));
    runFrames(3);
    const panel = q('[data-testid="analog-panel"]')!;
    expect(panel.getAttribute("data-panel")).toBe("empty");
    expect(panel.textContent).toContain("Indíts el egy számot");
    // a sáv a rajz alatt van, nem a gép tetején, és nem a rajz helyéből vesz el
    expect(panel.classList.contains("absolute")).toBe(true);
    expect([...panel.classList].some((c) => c.startsWith("bottom-"))).toBe(true);
    expect([...panel.classList].some((c) => c.startsWith("top-"))).toBe(false);
    expect(q('[data-testid="analog-source-badge"]')?.textContent).toBe("Nem szól semmi");
    expect(q('[data-testid="analog-readout"]')?.textContent).toBe("");
    click("btn-analog-open-library");
    expect(useAppStore.getState().activeView).toBe("library");

    act(() => useAppStore.setState({ connectionPhase: "disconnected" }));
    const p2 = q('[data-testid="analog-panel"]')!;
    expect(p2.getAttribute("data-panel")).toBe("offline");
    expect(p2.textContent).toBe("Nincs kapcsolat a motorral: a gépek állnak.");
    expect(q('[data-testid="btn-analog-open-library"]')).toBeNull();
    expect(q('[data-testid="analog-drawing"]')?.className).toContain("opacity-50");
  });

  it("angolul a rajz feliratai és a nevek is angolok", () => {
    act(() => useAppStore.setState({ lang: "en" }));
    useDspStore.setState({ analogMachine: "tt" });
    act(() => root.render(<AnalogStage />));
    runFrames(3);
    expect(q('[data-testid="analog-drawing"]')?.getAttribute("aria-label")).toBe(
      "Turntable, Metal style: playing, 0:30 / 1:40"
    );
    expect(q('[data-testid="analog-drawing"] svg')?.textContent).toContain("33⅓ rpm");
    expect(q('[data-testid="analog-readout"]')?.textContent).toBe("Position 0:30 / 1:40");
    click("btn-analog-machine-reel");
    expect(q('[data-testid="analog-drawing"] svg')?.textContent).toContain("Time");
    expect(q('[data-testid="analog-drawing"] svg')?.textContent).toContain("9.5");
  });
});
