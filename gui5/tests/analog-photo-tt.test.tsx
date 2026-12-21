/**
 * „Fotó – élő” lemezjátszó (F5): a tiszta számítás (`photoTurntable`, F1b-kalibráció) és a valódi `AnalogStage` +
 * `PhotoTurntableDrawing`. Adat: a közös `stepMotion` (tányérszög, `stepArm` karállás) a lejátszó pozíciójából; a címkén a
 * valódi cím / előadó / borító. Gomb, tekerősáv, `filter`, `mask`, CSS-átmenet és saját képkockakérés nincs.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { armTargetAngle, TT } from "@/analog/analogMath";
import {
  PHOTO_TURNTABLE_ARM_CALIBRATION,
  PHOTO_TURNTABLE_PLATE_CALIBRATION,
  type Point2D,
} from "@/analog/photoCalibration";
import { PHOTO_ARM_FRAME_COUNT, PHOTO_ARM_PHASE_MAX, photoArmFrame, photoArmPhase } from "@/analog/photoTurntable";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { AnalogStage } from "@/views/sound/AnalogStage";
import { PHOTO_TT_PARTS, PHOTO_TT_ROTATING_PARTS } from "@/views/sound/analog/PhotoTurntableDrawing";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const GUI5 = process.cwd();
const ARM = PHOTO_TURNTABLE_ARM_CALIBRATION;
const TIPS = ARM.stylusTips;

/** A `photoArmTransform` SVG-transzformációjának alkalmazása egy pontra (üres: azonosság). */
function applyArmTransform(tr: string, p: Point2D): Point2D {
  if (tr === "") return p;
  const m = /^rotate\(([-\d.]+) ([\d.]+) ([\d.]+)\) translate\(([\d.]+) ([\d.]+)\) scale\(([\d.]+)\) translate\(([-\d.]+) ([-\d.]+)\)$/.exec(tr);
  expect(m, tr).not.toBeNull();
  const [deg, px, py, , , s] = m!.slice(1, 7).map(Number) as [number, number, number, number, number, number];
  const x = px + (p.x - px) * s;
  const y = py + (p.y - py) * s;
  const a = (deg * Math.PI) / 180;
  return { x: px + (x - px) * Math.cos(a) - (y - py) * Math.sin(a), y: py + (x - px) * Math.sin(a) + (y - py) * Math.cos(a) };
}

/** A pont normált sugara egy ellipszisben (1 = a peremén). */
const ellR = (e: { cx: number; cy: number; rx: number; ry: number }, p: Point2D) => Math.hypot((p.x - e.cx) / e.rx, (p.y - e.cy) / e.ry);

describe("„Fotó – élő” lemezjátszó (F5): tiszta számítás", () => {
  it("a karfázis: álló gépnél 0 (parkoló), a lemez elején 1, a végén 7, pozíció nélkül a lemez közepén; monoton nő", () => {
    expect(photoArmPhase(armTargetAngle("stopped", null))).toBe(0);
    expect(photoArmPhase(armTargetAngle("playing", 0))).toBeCloseTo(1, 6);
    expect(photoArmPhase(armTargetAngle("playing", 1))).toBeCloseTo(PHOTO_ARM_PHASE_MAX, 6);
    expect(photoArmPhase(armTargetAngle("playing", 0.5))).toBeCloseTo(4, 6);
    expect(photoArmPhase(armTargetAngle("paused", null))).toBeCloseTo(1 + 6 * ((TT.RSTART - TT.RMID) / (TT.RSTART - TT.REND)), 6);
    let prev = -1;
    for (let deg = TT.REST - 5; deg <= armTargetAngle("playing", 1) + 5; deg += 0.25) {
      const u = photoArmPhase(deg);
      expect(u, `${deg}°`).toBeGreaterThanOrEqual(prev);
      expect(u).toBeGreaterThanOrEqual(0);
      expect(u).toBeLessThanOrEqual(PHOTO_ARM_PHASE_MAX);
      prev = u;
    }
  });

  it("egész fázisnál a saját képkocka látszik a saját helyén; parkoláskor a 0. és az 1. áttűnik", () => {
    for (let k = 0; k < PHOTO_ARM_FRAME_COUNT; k++) {
      const f = photoArmFrame(k);
      expect(f.transform, `${k}`).toBe("");
      expect(f.opacity.map((o, i) => (i === k ? o === 1 : o === 0)).every(Boolean), `${k}: ${f.opacity}`).toBe(true);
      expect(f.tip).toEqual(TIPS[k]);
    }
    const half = photoArmFrame(0.5);
    expect(half.transform).toBe("");
    expect(half.opacity.slice(0, 2)).toEqual([0.5, 0.5]);
    expect(half.opacity.slice(2).every((o) => o === 0)).toBe(true);
  });

  it("a lemezen a tű folyamatosan halad: a látható képkocka tűhegye a forgatás után pontosan a két szomszéd közti egyenesen van, ugrás nélkül", () => {
    let prevTip: Point2D | null = null;
    let maxStep = 0;
    for (let u = 1; u <= PHOTO_ARM_PHASE_MAX + 1e-9; u += 0.01) {
      const f = photoArmFrame(u);
      expect(f.opacity.filter((o) => o > 0).length, `${u}`).toBe(1);
      const j = f.opacity.indexOf(1);
      expect(Math.abs(j - u), `${u}: a legközelebbi képkocka`).toBeLessThanOrEqual(0.5 + 1e-9);
      const drawn = applyArmTransform(f.transform, TIPS[j]!);
      expect(Math.hypot(drawn.x - f.tip.x, drawn.y - f.tip.y), `${u.toFixed(2)}: tűhegy`).toBeLessThan(0.05);
      if (prevTip) maxStep = Math.max(maxStep, Math.hypot(f.tip.x - prevTip.x, f.tip.y - prevTip.y));
      prevTip = f.tip;
    }
    // 0,01-es fázislépésre a tű legfeljebb fél képpontot mozdul (a képkockaváltásnál sem ugrik)
    expect(maxStep).toBeLessThan(0.5);
    // a forgatás kicsi: a félúton legfeljebb ~1,5° és ~3% nagyítás
    for (let k = 1; k < PHOTO_ARM_PHASE_MAX; k++) {
      const m = /rotate\(([-\d.]+)[^)]*\).*scale\(([\d.]+)\)/.exec(photoArmFrame(k + 0.499).transform)!;
      expect(Math.abs(Number(m[1])), `${k}: szög`).toBeLessThan(1.6);
      expect(Math.abs(Number(m[2]) - 1), `${k}: nagyítás`).toBeLessThan(0.03);
    }
  });

  it("a tűhegyek a fotón: a külső barázda a lemez peremén, a belső kifutás a lemezen, de a címkén kívül; a parkoló fej a lemezen kívül", () => {
    const vinyl = PHOTO_TURNTABLE_PLATE_CALIBRATION.platterVinylEllipse;
    const label = PHOTO_TURNTABLE_PLATE_CALIBRATION.centerLabelEllipse;
    expect(Math.abs(ellR(vinyl, TIPS[1]!) - 1)).toBeLessThan(0.08);
    expect(ellR(vinyl, TIPS[7]!)).toBeLessThan(1);
    expect(ellR(label, TIPS[7]!)).toBeGreaterThan(1.2);
    expect(ellR(vinyl, TIPS[0]!)).toBeGreaterThan(1.1);
    // a lemezen a tű a pozícióval a középpont felé halad
    for (let k = 2; k < PHOTO_ARM_FRAME_COUNT; k++) expect(ellR(vinyl, TIPS[k]!)).toBeLessThan(ellR(vinyl, TIPS[k - 1]!));
  });

  it("F1b: a képkockák és a talp kicsik (≤ 8 KB / kép), mindegyik WebP, a 8 képkocka közös vászonméretű", () => {
    const dir = path.resolve(GUI5, "src/assets/plates");
    const sizes: number[] = [];
    const dims = new Set<string>();
    for (const n of [...Array.from({ length: 8 }, (_, i) => `turntable_tonearm_${i}.webp`), "turntable_gimbal_base.webp"]) {
      const buf = fs.readFileSync(path.join(dir, n));
      expect(buf.subarray(0, 4).toString("latin1"), n).toBe("RIFF");
      expect(buf.subarray(8, 12).toString("latin1"), n).toBe("WEBP");
      expect(buf.length, n).toBeLessThanOrEqual(8 * 1024);
      sizes.push(buf.length);
      // VP8X fejléc: a vászon szélessége és magassága 24 bites, mínusz egy
      if (n.startsWith("turntable_tonearm_")) {
        expect(buf.subarray(12, 16).toString("latin1"), n).toBe("VP8X");
        const w = 1 + buf.readUIntLE(24, 3);
        const h = 1 + buf.readUIntLE(27, 3);
        dims.add(`${w}x${h}`);
      }
    }
    expect([...dims]).toEqual([`${ARM.frameRect.width}x${ARM.frameRect.height}`]);
    expect(sizes.reduce((a, b) => a + b, 0)).toBeLessThan(50 * 1024);
  });
});

describe("„Fotó – élő” lemezjátszó (F5): a valódi AnalogStage", () => {
  let container: HTMLDivElement;
  let root: Root;
  let rafQueue: Array<FrameRequestCallback>;
  let now: number;
  let wall: number;
  let reduced: boolean;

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
    rafQueue = [];
    now = 10_000;
    wall = 1_700_000_000_000;
    reduced = false;
    vi.spyOn(wsSession, "subscribeSpectrum").mockImplementation(() => () => {});
    vi.spyOn(wsSession, "sendEngineMessage").mockReturnValue(true);
    vi.spyOn(window, "requestAnimationFrame").mockImplementation((cb) => {
      rafQueue.push(cb);
      return rafQueue.length;
    });
    vi.spyOn(window, "cancelAnimationFrame").mockImplementation(() => {});
    vi.spyOn(performance, "now").mockImplementation(() => now);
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
      analogMachine: "tt",
      analogStyles: { reel: "metal", tt: "photo", vu: "card", led: "card" },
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
  const discDeg = () => Number(/rotate\(([-\d.]+)\)/.exec(part("disc")?.getAttribute("transform") ?? "")?.[1]);
  const visibleFrames = () =>
    Array.from({ length: PHOTO_ARM_FRAME_COUNT }, (_, i) => i).filter((i) => part(`armf${i}`)?.getAttribute("visibility") === "visible");
  /** a kirajzolt tűhegy: a látható képkocka tűhegye a karcsoport transzformációjával */
  const drawnTip = () => {
    const vis = visibleFrames();
    expect(vis.length).toBe(1);
    return applyArmTransform(part("arm")?.getAttribute("transform") ?? "", TIPS[vis[0]!]!);
  };
  const expectTipAtProgress = (p: number, tol = 0.6) => {
    const f = photoArmFrame(photoArmPhase(armTargetAngle("playing", p)));
    const t = drawnTip();
    expect(Math.hypot(t.x - f.tip.x, t.y - f.tip.y), `p=${p}: (${t.x.toFixed(1)}, ${t.y.toFixed(1)})`).toBeLessThan(tol);
  };
  const click = (id: string) => act(() => q(`[data-testid="${id}"]`)?.dispatchEvent(new MouseEvent("click", { bubbles: true })));

  it("a rajz: fotóalaplap, egy SVG a címkével, a csappal, a talppal és a 8 képkockával; gomb, tekerősáv és fókuszálható elem nincs", () => {
    act(() => root.render(<AnalogStage />));
    runFrames(3);
    const drawing = q('[data-testid="analog-drawing"]')!;
    expect(drawing.getAttribute("data-look")).toBe("photo");
    expect(drawing.getAttribute("aria-label")).toContain("Fotó – élő");
    expect(q('[data-testid="btn-analog-style-photo"]')?.getAttribute("aria-pressed")).toBe("true");
    const host = q('[data-testid="analog-photo-tt"]')!;
    expect(host.getAttribute("aria-hidden")).toBe("true");
    for (const p of PHOTO_TT_PARTS) expect(part(p), p).not.toBeNull();
    expect(host.querySelectorAll("img").length).toBe(1);
    expect(host.querySelector("img")!.getAttribute("alt")).toBe("");
    expect(host.querySelectorAll("svg").length).toBe(1);
    // a csap ugyanabból a fotóból, a talp, a 8 képkocka
    expect(host.querySelectorAll("svg image").length).toBe(1 + 1 + PHOTO_ARM_FRAME_COUNT);
    expect(part("spindle")?.getAttribute("href")).toBe(host.querySelector("img")!.getAttribute("src"));
    expect(drawing.querySelectorAll("button, input, a, [role='button'], [role='slider'], [tabindex]").length).toBe(0);
    expect(drawing.querySelectorAll("mask, filter").length).toBe(0);
    for (const el of drawing.querySelectorAll<HTMLElement | SVGElement>("*")) {
      expect(el.getAttribute("style") ?? "").not.toMatch(/filter|mask|transition|will-change/);
    }
    // a pozíció számkijelzése az AnalogStage-ben marad
    expect(q('[data-testid="analog-readout"]')?.textContent).toBe("Pozíció 0:30 / 1:40");
  });

  it("lejátszás: a címke forog, a kar a pozíció szerinti helyen áll; szünetben a címke megáll, a kar a helyén marad", () => {
    act(() => root.render(<AnalogStage />));
    runFrames(90);
    expectTipAtProgress(0.3);
    expect(part("runglow")?.getAttribute("opacity")).toBe("1");
    const d0 = discDeg();
    runFrames(10);
    expect(discDeg()).not.toBe(d0);
    // forgó csoport: nincs mask és filter, és csak a címke forog
    for (const name of PHOTO_TT_ROTATING_PARTS) {
      const g = part(name)!;
      expect(g.getAttribute("transform")).toMatch(/^rotate\(/);
      for (const el of [g, ...g.querySelectorAll("*")]) {
        for (const a of ["mask", "filter"]) expect(el.hasAttribute(a), `<${el.tagName} ${a}>`).toBe(false);
      }
    }
    // szünet: a forgás lelassul és megáll, a kar nem mozdul
    const armBefore = part("arm")?.getAttribute("transform");
    const visBefore = visibleFrames();
    setMedia({ playing: false, position: 30 });
    runFrames(240);
    const d1 = discDeg();
    runFrames(20);
    expect(discDeg()).toBe(d1);
    expect(part("runglow")?.getAttribute("opacity")).toBe("0");
    expect(visibleFrames()).toEqual(visBefore);
    expect(part("arm")?.getAttribute("transform")).toBe(armBefore);
    expect(q('[data-testid="analog-drawing"]')?.getAttribute("data-state")).toBe("paused");
  });

  it("tekerés: a kar simán (stepArm) az új pozícióhoz megy; a szám végén a belső kifutásnál, megállításkor parkol", () => {
    act(() => root.render(<AnalogStage />));
    runFrames(90);
    setMedia({ position: 80 });
    runFrames(2);
    // két képkocka után még úton van (nem ugrik a célra)
    const mid = drawnTip();
    const target = photoArmFrame(photoArmPhase(armTargetAngle("playing", 0.8))).tip;
    expect(Math.hypot(mid.x - target.x, mid.y - target.y)).toBeGreaterThan(5);
    runFrames(120);
    expectTipAtProgress(0.8);
    // a szám vége: a tű a belső kifutáson (7. képkocka a saját helyén)
    setMedia({ position: 100 });
    runFrames(120);
    expect(visibleFrames()).toEqual([PHOTO_ARM_PHASE_MAX]);
    expect(part("arm")?.hasAttribute("transform")).toBe(false);
    // megállítás (nincs lejátszott szám): a kar visszaáll a támaszra, a 0. képkocka a saját helyén
    setMedia({ available: false, playing: false, duration: 0, position: 0, fmt: null });
    runFrames(300);
    expect(q('[data-testid="analog-drawing"]')?.getAttribute("data-state")).toBe("stopped");
    expect(visibleFrames()).toEqual([0]);
    expect(part("armf0")?.getAttribute("opacity")).toBe("1");
    expect(part("arm")?.hasAttribute("transform")).toBe(false);
  });

  it("kevesebb mozgás: a címke nem forog, a kar azonnal a helyén", () => {
    reduced = true;
    act(() => root.render(<AnalogStage />));
    runFrames(3);
    expect(discDeg()).toBe(0);
    expectTipAtProgress(0.3);
    runFrames(30);
    expect(discDeg()).toBe(0);
    expect(q('[data-testid="analog-caption"]')?.textContent).toContain("Kevesebb mozgás");
  });

  it("a címkén a borító, illetve a cím és az előadó; „AQULIFY” csak adat nélkül (a lemezzel forog)", () => {
    setMedia({ title: "", artist: "" });
    act(() => root.render(<AnalogStage />));
    runFrames(3);
    expect(part("labelbrand")?.textContent).toBe("AQULIFY");
    expect(part("disc")!.contains(part("labelbrand"))).toBe(true);
    setMedia({ title: "Minta cím", artist: "Minta előadó" });
    runFrames(3);
    expect(part("labeltext")?.textContent).toBe("Minta címMinta előadó");
    expect(part("disc")!.contains(part("labeltext"))).toBe(true);
    expect(part("labelbrand")).toBeNull();
    setMedia({ title: "Nagyon hosszú cím, ami nem fér el a címkén", artist: "" });
    runFrames(3);
    expect(part("labeltext")?.querySelector("text")?.textContent).toBe("Nagyon hosszú c…");
    setMedia({ title: "Minta cím", artist: "Minta előadó" });
    act(() => usePlayerStore.setState({ mediaArtUrl: "data:image/png;base64,AAAA" }));
    const art = part("art")!;
    expect(art.getAttribute("href")).toBe("data:image/png;base64,AAAA");
    expect(part("disc")!.contains(art)).toBe(true);
    const clip = /url\(#([^)]+)\)/.exec(art.getAttribute("clip-path") ?? "")![1]!;
    expect(Number(container.querySelector(`[id="${clip}"] circle`)?.getAttribute("r"))).toBeLessThan(
      PHOTO_TURNTABLE_PLATE_CALIBRATION.centerLabelEllipse.rx
    );
    expect(part("labeltext")).toBeNull();
    // a címke a fotó címkeellipszisére lapul
    const { cx, cy, rx, ry } = PHOTO_TURNTABLE_PLATE_CALIBRATION.centerLabelEllipse;
    expect(part("disc")!.parentElement!.getAttribute("transform")).toBe(`translate(${cx} ${cy}) scale(1 ${(ry / rx).toFixed(4)})`);
  });

  it("R22: a díszítő rétegek (fejárnyék, lámpafény) `an-fx` osztályúak, a kar, a címke és a talp nem", () => {
    act(() => root.render(<AnalogStage />));
    runFrames(3);
    const fx = [...container.querySelectorAll('[data-testid="analog-photo-tt"] .an-fx')];
    expect(fx.map((e) => e.getAttribute("data-part")).sort()).toEqual(["armshadow", "runglow"]);
    for (const p of PHOTO_TT_PARTS.filter((n) => n !== "armshadow" && n !== "runglow")) {
      expect(part(p)?.closest(".an-fx"), p).toBeNull();
    }
  });

  it("stílusváltás oda-vissza: a Fém rajz visszajön, a mentett „photo” a lemezjátszónál megmarad", () => {
    act(() => root.render(<AnalogStage />));
    click("btn-analog-style-metal");
    expect(q('[data-testid="analog-photo-tt"]')).toBeNull();
    expect(q('[data-testid="analog-drawing"]')?.getAttribute("data-look")).toBe("metal");
    click("btn-analog-style-photo");
    expect(q('[data-testid="analog-photo-tt"]')).not.toBeNull();
    expect(JSON.parse(localStorage.getItem("aqulify_analog_styles")!).tt).toBe("photo");
  });

  it("a fotós lemezjátszó forrásában nincs álszignál, saját hurok, gomb, tekerősáv, CSS-átmenet vagy bizonyítatlan állítás", () => {
    for (const f of ["src/views/sound/analog/PhotoTurntableDrawing.tsx", "src/analog/photoTurntable.ts"]) {
      const src = fs.readFileSync(path.resolve(GUI5, f), "utf8");
      expect(src, f).not.toMatch(
        /meterSignal|AudioContext|requestAnimationFrame|onTogglePlay|onSeek|transition\s*:|willChange|will-change\s*:|ANSI|WCAG|Calibrated|STEREO LP/
      );
    }
  });
});
