/**
 * „Fotó – élő” VU-mérőpár (F6): a tiszta számítás (`photoVu`, F2-homográfia) és a valódi `AnalogStage` + `PhotoVuDrawing`.
 * Adat: a közös `stepNeedle` ballisztika, a `dspStore.vuRef` (−18 / −14 / −12) és a `peakLampL/R`; gomb, `filter`,
 * `mask` és saját képkockakérés nincs. Telefonon (< 600 px) a két mérő egymás alatt, mérőnként külön kivágással.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { needleAngleDeg, VU_REF_OPTIONS, vuToFraction } from "@/analog/analogMath";
import {
  invertHomography,
  isPointInVuWindow,
  PHOTO_PLATE_RESOLUTION,
  PHOTO_VU_CALIBRATION,
  PHOTO_VU_CANONICAL,
  projectPoint,
  vuScalePointScreen,
} from "@/analog/photoCalibration";
import {
  PHOTO_VU_CROPS,
  PHOTO_VU_NARROW_PX,
  PHOTO_VU_NEEDLE_LEN,
  PHOTO_VU_REF_LABEL,
  PHOTO_VU_WIDE_CROP,
  photoVuNeedleTransform,
  photoVuScaleAngle,
} from "@/analog/photoVu";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { AnalogStage } from "@/views/sound/AnalogStage";
import { PHOTO_VU_PARTS } from "@/views/sound/analog/PhotoVuDrawing";
import type { SpectrumMessage } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const GUI5 = process.cwd();
const SIDES = ["left", "right"] as const;

/** A tű a kirajzolt `matrix`-ból visszaszámolva: a forgáspont és a hegy a képen, és a szög az ablak síkjában. */
function readNeedle(transform: string, side: (typeof SIDES)[number]) {
  const m = transform.slice(7, -1).split(",").map(Number);
  const pivot = { x: m[4]!, y: m[5]! };
  const tip = { x: m[4]! - m[2]! * PHOTO_VU_NEEDLE_LEN, y: m[5]! - m[3]! * PHOTO_VU_NEEDLE_LEN };
  const inv = invertHomography(PHOTO_VU_CALIBRATION[side].homography);
  const p = projectPoint(inv, pivot.x, pivot.y);
  const t = projectPoint(inv, tip.x, tip.y);
  return { deg: (Math.atan2(t.x - p.x, p.y - t.y) * 180) / Math.PI, pivot, tip, pivotCanonical: p };
}

describe("„Fotó – élő” VU (F6): tiszta számítás", () => {
  it("a skála −20 / 0 / +3 VU jelei, a számok és a tű hegye mindkét ablakban a fotó ablakán belül vannak", () => {
    for (const side of SIDES) {
      for (const vu of [-20, -7, 0, 3]) {
        for (const r of [PHOTO_VU_CANONICAL.subArcRadius, PHOTO_VU_CANONICAL.arcRadius, PHOTO_VU_CANONICAL.arcRadius + 29]) {
          expect(isPointInVuWindow(side, vuScalePointScreen(side, vu, r), 2), `${side} ${vu} VU r=${r}`).toBe(true);
        }
      }
    }
  });

  it("0 VU-nál a tű szöge pontosan a „0” skálajel szöge (ugyanaz a vuToFraction → needleAngleDeg lánc)", () => {
    for (const side of SIDES) {
      const n = readNeedle(photoVuNeedleTransform(side, vuToFraction(0)), side);
      expect(n.deg - 90).toBeCloseTo(photoVuScaleAngle(0), 1);
      expect(Math.hypot(n.pivotCanonical.x - PHOTO_VU_CANONICAL.pivot.x, n.pivotCanonical.y - PHOTO_VU_CANONICAL.pivot.y)).toBeLessThan(0.05);
      // a hegy a képen a pontos vetítés helyén van
      const exact = vuScalePointScreen(side, 0, PHOTO_VU_NEEDLE_LEN);
      expect(Math.hypot(n.tip.x - exact.x, n.tip.y - exact.y), side).toBeLessThan(0.3);
    }
    expect(photoVuScaleAngle(3)).toBeCloseTo(-90 + needleAngleDeg(1), 6);
  });

  it("a telefonos kivágások egyforma méretűek, a képen belül vannak, és tartalmazzák az ablakot, a lámpát és a feliratot", () => {
    expect(PHOTO_VU_NARROW_PX).toBe(600);
    expect(PHOTO_VU_CROPS[0].width).toBe(PHOTO_VU_CROPS[1].width);
    expect(PHOTO_VU_CROPS[0].height).toBe(PHOTO_VU_CROPS[1].height);
    SIDES.forEach((side, i) => {
      const c = PHOTO_VU_CROPS[i]!;
      const inC = (x: number, y: number) => x >= c.x && x <= c.x + c.width && y >= c.y && y <= c.y + c.height;
      expect(c.x >= 0 && c.y >= 0 && c.x + c.width <= PHOTO_PLATE_RESOLUTION.width && c.y + c.height <= PHOTO_PLATE_RESOLUTION.height).toBe(true);
      const cal = PHOTO_VU_CALIBRATION[side];
      for (const p of cal.windowQuad) expect(inC(p.x, p.y), `${side} ablak`).toBe(true);
      const l = cal.peakLamp;
      expect(inC(l.cx - l.rx, l.cy - l.ry) && inC(l.cx + l.rx, l.cy + l.ry), `${side} lámpa`).toBe(true);
      const lb = PHOTO_VU_REF_LABEL[i]!;
      expect(inC(lb.x - 100, lb.y) && inC(lb.x + 100, lb.y), `${side} felirat`).toBe(true);
      // a felirat az ablak alsó pereme alatt van: a tű nem keresztezi
      expect(lb.y - lb.size).toBeGreaterThan(Math.max(cal.windowQuad[2].y, cal.windowQuad[3].y) + 8);
    });
  });
});

describe("„Fotó – élő” VU (F6): a valódi AnalogStage", () => {
  let container: HTMLDivElement;
  let root: Root;
  let spectrumListener: ((m: SpectrumMessage) => void) | null;
  let rafQueue: Array<FrameRequestCallback>;
  let now: number;
  let reduced: boolean;
  let widthDesc: PropertyDescriptor | undefined;
  let heightDesc: PropertyDescriptor | undefined;

  beforeAll(() => {
    const code = fs.readFileSync(path.resolve(GUI5, "../gui_i18n.js"), "utf8");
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
    widthDesc = Object.getOwnPropertyDescriptor(HTMLElement.prototype, "clientWidth");
    heightDesc = Object.getOwnPropertyDescriptor(HTMLElement.prototype, "clientHeight");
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
    vi.spyOn(Date, "now").mockImplementation(() => 1_700_000_000_000);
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
      analogMachine: "vu",
      analogStyles: { reel: "metal", tt: "metal", vu: "photo", led: "card" },
      vuRef: -14,
    });
    act(() =>
      usePlayerStore.setState({
        media: {
          ...usePlayerStore.getState().media,
          available: true,
          live: false,
          playing: true,
          position: 30,
          duration: 100,
          title: "",
          artist: "",
          artId: "",
          positionAtMs: Date.now(),
        },
      })
    );
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    vi.restoreAllMocks();
    delete (window as unknown as { matchMedia?: unknown }).matchMedia;
    if (widthDesc) Object.defineProperty(HTMLElement.prototype, "clientWidth", widthDesc);
    if (heightDesc) Object.defineProperty(HTMLElement.prototype, "clientHeight", heightDesc);
  });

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

  /** Szintek a motor `spectrum` üzenetével, sok képkockán át (a tű beáll). */
  function feed(msg: Omit<SpectrumMessage, "type">, rounds = 60) {
    for (let k = 0; k < rounds; k++) {
      act(() => spectrumListener?.({ type: "spectrum", ...msg }));
      runFrames(2);
    }
  }

  const q = (sel: string) => container.querySelector(sel);
  const part = (name: string) => q(`[data-testid="analog-drawing"] [data-part="${name}"]`) as SVGElement | null;
  const needle = (i: 0 | 1) => readNeedle(part(`needle${i}`)?.getAttribute("transform") ?? "", SIDES[i]);
  const click = (id: string) => act(() => q(`[data-testid="${id}"]`)?.dispatchEvent(new MouseEvent("click", { bubbles: true })));

  it("a VU „Fotó – élő” rajza: fotóalaplap, ablakonként egy SVG a fotó képterében, a képkocka-részek; gomb és fókuszálható elem nincs", () => {
    act(() => root.render(<AnalogStage />));
    runFrames(3);
    const drawing = q('[data-testid="analog-drawing"]')!;
    expect(drawing.getAttribute("data-look")).toBe("photo");
    expect(drawing.getAttribute("aria-label")).toContain("Fotó – élő");
    expect(q('[data-testid="btn-analog-style-photo"]')?.getAttribute("aria-pressed")).toBe("true");
    const host = q('[data-testid="analog-photo-vu"]')!;
    expect(host.getAttribute("aria-hidden")).toBe("true");
    expect(host.getAttribute("data-layout")).toBe("pair");
    for (const p of PHOTO_VU_PARTS) expect(part(p), p).not.toBeNull();
    const imgs = [...host.querySelectorAll("img")];
    expect(imgs.length).toBe(1);
    expect(imgs[0]!.getAttribute("alt")).toBe("");
    const faces = [...host.querySelectorAll<SVGElement>("svg[data-meter]")];
    expect(faces.length).toBe(2);
    faces.forEach((face, i) => {
      // az SVG pontosan az ablak befoglalója, képponthelyes koordinátákkal; a tű a saját ablakában van
      const [tl, tr, br] = PHOTO_VU_CALIBRATION[SIDES[i]!].windowQuad;
      const y = Math.min(tl.y, tr.y);
      expect(face.getAttribute("viewBox")).toBe(`${tl.x} ${y} ${tr.x - tl.x} ${br.y - y}`);
      expect(face.style.left).toBe(`${tl.x}px`);
      expect(face.style.top).toBe(`${y}px`);
      expect(face.querySelector(`[data-part="needle${i}"]`)).not.toBeNull();
      // a skálavonások a pontos vetítés helyén vannak
      for (const vu of [-20, -7, 0, 3]) {
        const l = face.querySelector(`line[data-vu="${vu}"]`)!;
        const end = vuScalePointScreen(SIDES[i]!, vu, PHOTO_VU_CANONICAL.arcRadius + 14);
        expect(Math.hypot(Number(l.getAttribute("x2")) - end.x, Number(l.getAttribute("y2")) - end.y), `${i} ${vu}`).toBeLessThan(0.05);
      }
    });
    expect(drawing.querySelectorAll("button, input, a, [role='button'], [role='slider'], [tabindex]").length).toBe(0);
    expect(drawing.querySelectorAll("mask, filter, clipPath").length).toBe(0);
    for (const el of drawing.querySelectorAll<HTMLElement | SVGElement>("*")) {
      expect(el.getAttribute("style") ?? "").not.toMatch(/filter|mask/);
    }
    // a dBFS-számkijelzés az AnalogStage-ben marad
    feed({ peak: -9, peak_l: -9, peak_r: -21, rms_l: -12, rms_r: -24 }, 3);
    expect(q('[data-testid="analog-readout"]')?.textContent).toBe("Bal −12,0 dBFS RMS · Jobb −24,0 dBFS RMS");
  });

  it.each(VU_REF_OPTIONS)("0 VU-nál (RMS = a %s dBFS-es referencia) mindkét tű a „0” skálajelre mutat (DOM-ból mérve)", (ref) => {
    useDspStore.setState({ vuRef: ref });
    act(() => root.render(<AnalogStage />));
    feed({ peak: ref + 3, peak_l: ref + 3, peak_r: ref + 3, rms_l: ref, rms_r: ref });
    for (const i of [0, 1] as const) {
      const { deg, pivot, tip } = needle(i);
      const svg = part(`needle${i}`)!.closest("svg")!;
      const zero = svg.querySelector('line[data-vu="0"]')!;
      // a „0” jel külső vége a tű egyenesén van, a kirajzolt képen mérve
      const [zx, zy] = [Number(zero.getAttribute("x2")), Number(zero.getAttribute("y2"))];
      const off = Math.abs((tip.x - pivot.x) * (zy - pivot.y) - (tip.y - pivot.y) * (zx - pivot.x)) / Math.hypot(tip.x - pivot.x, tip.y - pivot.y);
      expect(off, `${ref}/${i}: a tű és a „0” jel távolsága`).toBeLessThan(2);
      expect(Math.abs(deg - needleAngleDeg(vuToFraction(0)))).toBeLessThanOrEqual(0.5);
    }
    const label = `0 VU = −${Math.abs(ref)} dBFS`;
    expect(part("vuref0")?.textContent).toBe(label);
    expect(part("vuref1")?.textContent).toBe(label);
  });

  it("a referencia váltása (−14 → −18) a feliratot és a tű célkitérését is frissíti", () => {
    act(() => root.render(<AnalogStage />));
    feed({ peak: -11, peak_l: -11, peak_r: -11, rms_l: -14, rms_r: -14 });
    const at14 = needle(0).deg;
    expect(part("vuref0")?.textContent).toBe("0 VU = −14 dBFS");
    click("btn-analog-vuref-18");
    expect(useDspStore.getState().vuRef).toBe(-18);
    expect(part("vuref0")?.textContent).toBe("0 VU = −18 dBFS");
    feed({ peak: -11, peak_l: -11, peak_r: -11, rms_l: -14, rms_r: -14 });
    // ugyanaz a jel −18-as referenciánál +4 VU: a tű a +3 VU fölé, az ütközőig megy
    expect(needle(0).deg).toBeGreaterThan(at14 + 10);
    expect(needle(0).deg).toBeGreaterThan(needleAngleDeg(1) - 0.5);
  });

  it("a tű a közös ballisztikával mozog: fokozatosan indul, kis túllendüléssel áll be (stepNeedle)", () => {
    act(() => root.render(<AnalogStage />));
    feed({ peak: -60, peak_l: -60, peak_r: -60, rms_l: -80, rms_r: -80 }, 20);
    const rest = needle(0).deg;
    const target = needleAngleDeg(vuToFraction(0));
    const seen: number[] = [];
    for (let k = 0; k < 60; k++) {
      act(() => spectrumListener?.({ type: "spectrum", peak: -11, peak_l: -11, peak_r: -11, rms_l: -14, rms_r: -14 }));
      runFrames(1);
      seen.push(needle(0).deg);
    }
    expect(seen[0]! - rest).toBeGreaterThan(0);
    expect(seen[0]!).toBeLessThan(target - 5); // nem ugrik azonnal a célra
    expect(Math.max(...seen)).toBeGreaterThan(target); // ζ = 0,81: kis túllendülés
    expect(Math.max(...seen)).toBeLessThan(target + 3);
    expect(Math.abs(seen[seen.length - 1]! - target)).toBeLessThan(0.6);
  });

  it("a csúcslámpa −1 dBFS fölötti csúcsnál a csatornáján világít, 1,5 s után kialszik; a számkijelzés is kimondja", () => {
    act(() => root.render(<AnalogStage />));
    feed({ peak: -0.5, peak_l: -0.5, peak_r: -12, rms_l: -10, rms_r: -20 }, 3);
    expect(part("lamp0")?.classList.contains("is-on")).toBe(true);
    expect(part("lamp1")?.classList.contains("is-on")).toBe(false);
    expect(q('[data-testid="analog-readout"]')?.textContent).toBe(
      "Bal −10,0 dBFS RMS · Jobb −20,0 dBFS RMS · Csúcs a bal csatornán"
    );
    // −1 dBFS alatt (−2) nem gyullad ki
    feed({ peak: -2, peak_l: -12, peak_r: -2, rms_l: -10, rms_r: -20 }, 3);
    expect(part("lamp1")?.classList.contains("is-on")).toBe(false);
    now += 2000;
    feed({ peak: -12, peak_l: -12, peak_r: -12, rms_l: -10, rms_r: -20 }, 3);
    expect(part("lamp0")?.classList.contains("is-on")).toBe(false);
    expect(part("lamp1")?.classList.contains("is-on")).toBe(false);
  });

  it("R22: a díszítő rétegek (tűárnyék, üvegfény, lámpaderengés) `an-fx` osztályúak, a lényeges részek nem", () => {
    act(() => root.render(<AnalogStage />));
    const fx = [...container.querySelectorAll('[data-testid="analog-photo-vu"] .an-fx')];
    expect(fx.length).toBe(3 * 2);
    for (const p of PHOTO_VU_PARTS) expect(part(p)?.classList.contains("an-fx"), p).toBe(false);
    // a lámpa állapota (fátyol, mag) Alacsony grafikán is látszik
    for (const i of [0, 1]) {
      expect(part(`lamp${i}`)?.querySelector(".an-photo-lamp-veil:not(.an-fx)")).not.toBeNull();
      expect(part(`lamp${i}`)?.querySelector(".an-photo-lamp-core:not(.an-fx)")).not.toBeNull();
    }
  });

  it("telefonon (< 600 px) a két mérő egymás alatt, mérőnként külön kivágással; a tűk ott is mozognak", () => {
    Object.defineProperty(HTMLElement.prototype, "clientWidth", { configurable: true, get: () => 360 });
    Object.defineProperty(HTMLElement.prototype, "clientHeight", { configurable: true, get: () => 600 });
    act(() => root.render(<AnalogStage />));
    const host = q('[data-testid="analog-photo-vu"]')!;
    expect(host.getAttribute("data-layout")).toBe("stack");
    const cells = [...host.querySelectorAll<HTMLElement>(".an-photo-vu-stack > .an-photo-host")];
    expect(cells.length).toBe(2);
    cells.forEach((cell, i) => {
      expect(cell.getAttribute("data-meters")).toBe(String(i));
      expect(cell.querySelectorAll("svg[data-meter]").length).toBe(1);
      expect(cell.querySelector(`[data-part="needle${i}"]`)).not.toBeNull();
      expect(cell.querySelector(`[data-part="needle${1 - i}"]`)).toBeNull();
      expect(cell.querySelector(`[data-part="lamp${i}"]`)).not.toBeNull();
      // a kivágás a cellába illesztve: s = min(360/620, 600/480); az ablakdoboz pontosan a kivágás helyén és
      // méretén vág (a szomszéd mérő nem lóg be), a színpad benne a kivágás bal felső sarkával tolódik el
      const c = PHOTO_VU_CROPS[i]!;
      const s = Math.min(360 / c.width, 600 / c.height);
      const clip = cell.querySelector(":scope > .an-photo-crop") as HTMLElement;
      expect(clip).not.toBeNull();
      expect(parseFloat(clip.style.left)).toBeCloseTo((360 - c.width * s) / 2, 0);
      expect(parseFloat(clip.style.top)).toBeCloseTo((600 - c.height * s) / 2, 0);
      expect(parseFloat(clip.style.width)).toBeCloseTo(c.width * s, 0);
      expect(parseFloat(clip.style.height)).toBeCloseTo(c.height * s, 0);
      const st = (clip.querySelector(":scope > .an-photo-stage") as HTMLElement).style.transform;
      const m = /translate\(([-\d.]+)px, ([-\d.]+)px\) scale\(([\d.]+)\)/.exec(st)!;
      expect(Number(m[3])).toBeCloseTo(s, 4);
      expect(Number(m[1])).toBeCloseTo(-c.x * s, 0);
      expect(Number(m[2])).toBeCloseTo(-c.y * s, 0);
    });
    // a ballisztika és a lámpa a kivágásokon is ugyanúgy hat
    feed({ peak: -0.5, peak_l: -12, peak_r: -0.5, rms_l: -14, rms_r: -14 });
    expect(Math.abs(needle(0).deg - needleAngleDeg(vuToFraction(0)))).toBeLessThanOrEqual(0.5);
    expect(part("lamp1")?.classList.contains("is-on")).toBe(true);
    // az id-k a két kivágás SVG-iben is egyediek
    const ids = [...host.querySelectorAll("[id]")].map((e) => e.id);
    expect(new Set(ids).size).toBe(ids.length);
  });

  it("széles helyen (≥ 600 px) a két mérő egy képen marad", () => {
    Object.defineProperty(HTMLElement.prototype, "clientWidth", { configurable: true, get: () => 900 });
    Object.defineProperty(HTMLElement.prototype, "clientHeight", { configurable: true, get: () => 500 });
    act(() => root.render(<AnalogStage />));
    expect(q('[data-testid="analog-photo-vu"]')?.getAttribute("data-layout")).toBe("pair");
    expect(q(".an-photo-crop")).toBeNull();
    const st = (q(".an-photo-stage") as HTMLElement).style.transform;
    expect(Number(/scale\(([\d.]+)\)/.exec(st)![1])).toBeCloseTo(
      Math.min(900 / PHOTO_VU_WIDE_CROP.width, 500 / PHOTO_VU_WIDE_CROP.height),
      4
    );
  });

  it("stílusváltás oda-vissza: a Tömör kártya visszajön, a mentett „photo” a VU-nál megmarad", () => {
    act(() => root.render(<AnalogStage />));
    click("btn-analog-style-card");
    expect(q('[data-testid="analog-photo-vu"]')).toBeNull();
    expect(q('[data-testid="analog-drawing"]')?.getAttribute("data-look")).toBe("card");
    click("btn-analog-style-photo");
    expect(q('[data-testid="analog-photo-vu"]')).not.toBeNull();
    expect(JSON.parse(localStorage.getItem("aqulify_analog_styles")!).vu).toBe("photo");
  });

  it("a fotós VU forrásában nincs álszignál, saját hurok, gomb, átvett ballisztika vagy bizonyítatlan szabványállítás", () => {
    for (const f of ["src/views/sound/analog/PhotoVuDrawing.tsx", "src/analog/photoVu.ts", "src/views/sound/analog/photoStage.ts"]) {
      const src = fs.readFileSync(path.resolve(GUI5, f), "utf8");
      expect(src, f).not.toMatch(
        /meterSignal|AudioContext|requestAnimationFrame|onTogglePlay|onSeek|VU_TAU_SEC|VU_MARKS|ANSI|C16\.5|WCAG|Calibrated|IEC 60268/
      );
    }
  });
});
