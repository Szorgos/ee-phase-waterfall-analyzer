/**
 * „Fotó – élő” orsós magnó (F4): a tiszta számítás (`photoReel`) és a valódi `AnalogStage` + `PhotoReelDrawing`.
 * Adat: a közös `useAnalogFeed` / `stepMotion` / `formatClock` lánc; gomb, tekerősáv, `filter` és `mask` nincs.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { REEL, reelRadii } from "@/analog/analogMath";
import { PHOTO_REEL_CALIBRATION, reelTapeTangents } from "@/analog/photoCalibration";
import {
  PHOTO_REEL_DEG_OFFSET,
  PHOTO_REEL_SPRITE,
  PHOTO_REEL_SPRITE_CANON,
  photoPackRadius,
  photoReelFrame,
  photoReelTapePath,
} from "@/analog/photoReel";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { AnalogStage } from "@/views/sound/AnalogStage";
import { PHOTO_REEL_PARTS, PHOTO_REEL_ROTATING_PARTS } from "@/views/sound/analog/PhotoReelDrawing";
import type { SpectrumMessage } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const GUI5 = process.cwd();
const PLANE = PHOTO_REEL_CALIBRATION.canonicalPlane;

describe("„Fotó – élő” magnó (F4): tiszta számítás", () => {
  it("a tekercssugár területmegmaradással vetül: R0 → tMin, RMAX → tMax, és r1² + r2² állandó", () => {
    expect(photoPackRadius(REEL.R0)).toBeCloseTo(PLANE.tapeMinRadius, 6);
    expect(photoPackRadius(REEL.RMAX)).toBeCloseTo(PLANE.tapeMaxRadius, 6);
    const sum = PLANE.tapeMinRadius ** 2 + PLANE.tapeMaxRadius ** 2;
    for (const p of [0, 0.1, 0.37, 0.5, 0.9, 1]) {
      const { r1, r2 } = reelRadii(p);
      const a = photoPackRadius(r1);
      const b = photoPackRadius(r2);
      expect(a * a + b * b, `p = ${p}`).toBeCloseTo(sum, 4);
      // a fotós tekercs aránya ugyanaz, mint a pozíció: f = p a jobb oldalon
      expect((b * b - PLANE.tapeMinRadius ** 2) / (PLANE.tapeMaxRadius ** 2 - PLANE.tapeMinRadius ** 2)).toBeCloseTo(p, 6);
    }
  });

  it("az orsókép pereme pontosan a kalibrált peremsugárra esik (295/320-as mért arány)", () => {
    expect(PHOTO_REEL_SPRITE).toEqual({ size: 640, rimRadius: 295 });
    expect((PHOTO_REEL_SPRITE_CANON * PHOTO_REEL_SPRITE.rimRadius) / PHOTO_REEL_SPRITE.size).toBeCloseTo(PLANE.reelRadius, 9);
  });

  it("a szalag útja a két tekercs valódi külső érintőjéből indul és oda érkezik, minden pontja a képen belül", () => {
    for (const p of [0, 0.5, 1]) {
      const { r1, r2 } = reelRadii(p);
      const a = photoPackRadius(r1);
      const b = photoPackRadius(r2);
      const d = photoReelTapePath(a, b);
      const t = reelTapeTangents(a, b);
      const nums = d.match(/-?\d+(?:\.\d+)?/g)!.map(Number);
      expect(nums.every(Number.isFinite)).toBe(true);
      for (let i = 0; i < nums.length; i += 2) {
        expect(nums[i]!, `x @${p}`).toBeGreaterThanOrEqual(0);
        expect(nums[i]!, `x @${p}`).toBeLessThanOrEqual(1600);
        expect(nums[i + 1]!, `y @${p}`).toBeGreaterThanOrEqual(0);
        expect(nums[i + 1]!, `y @${p}`).toBeLessThanOrEqual(900);
      }
      expect(nums[0]).toBeCloseTo(t.left.packScreen.x, 1);
      expect(nums[1]).toBeCloseTo(t.left.packScreen.y, 1);
      expect(nums[nums.length - 2]).toBeCloseTo(t.right.packScreen.x, 1);
      expect(nums[nums.length - 1]).toBeCloseTo(t.right.packScreen.y, 1);
    }
    expect(photoReelTapePath(PLANE.tapeMaxRadius, PLANE.tapeMinRadius)).not.toBe(
      photoReelTapePath(PLANE.tapeMinRadius, PLANE.tapeMaxRadius)
    );
  });

  it("képkocka: az orsószög + a saját induló eltolás, a tekercs nagyítása ≤ 1", () => {
    const { r1, r2 } = reelRadii(0.25);
    const f = photoReelFrame({ reelDeg: [100, 200], reelRadius: [r1, r2] });
    expect(f.rotate).toEqual([`rotate(${(100 + PHOTO_REEL_DEG_OFFSET[0]).toFixed(1)}deg)`, `rotate(${(200 + PHOTO_REEL_DEG_OFFSET[1]).toFixed(1)}deg)`]);
    const s0 = Number(/scale\(([\d.]+)\)/.exec(f.packScale[0])![1]);
    const s1 = Number(/scale\(([\d.]+)\)/.exec(f.packScale[1])![1]);
    expect(s0).toBeCloseTo(photoPackRadius(r1) / PLANE.tapeMaxRadius, 4);
    expect(s1).toBeCloseTo(photoPackRadius(r2) / PLANE.tapeMaxRadius, 4);
    expect(s0).toBeLessThanOrEqual(1);
    expect(s0).toBeGreaterThan(s1); // p = 0,25: a bal (adó) tekercs a nagyobb
  });
});

describe("„Fotó – élő” magnó (F4): a valódi AnalogStage", () => {
  let container: HTMLDivElement;
  let root: Root;
  let rafQueue: Array<FrameRequestCallback>;
  let now: number;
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
    reduced = false;
    vi.spyOn(wsSession, "subscribeSpectrum").mockImplementation((l: (m: SpectrumMessage) => void) => {
      void l;
      return () => {};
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
      analogMachine: "reel",
      analogStyles: { reel: "photo", tt: "metal", vu: "card", led: "card" },
      vuRef: -14,
    });
    setMedia({ available: true, live: false, playing: true, position: 30, duration: 100, fmt: { rate: 48000, bits: 16 } });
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
  const part = (name: string) => q(`[data-testid="analog-drawing"] [data-part="${name}"]`) as HTMLElement | SVGElement | null;
  const deg = (name: string) => Number(/rotate\(([-\d.]+)deg\)/.exec(part(name)?.style.transform ?? "")?.[1]);
  const scale = (name: string) => Number(/scale\(([\d.]+)\)/.exec(part(name)?.style.transform ?? "")?.[1]);

  it("a magnó „Fotó – élő” rajza: fotóalaplap, orsónként 2D síkok, a képkocka-részek; gomb, tekerősáv és fókuszálható elem nincs", () => {
    act(() => root.render(<AnalogStage />));
    runFrames(3);
    const drawing = q('[data-testid="analog-drawing"]')!;
    expect(drawing.getAttribute("data-look")).toBe("photo");
    expect(drawing.getAttribute("aria-label")).toContain("Fotó – élő");
    expect(q('[data-testid="btn-analog-style-photo"]')?.getAttribute("aria-pressed")).toBe("true");
    const host = q('[data-testid="analog-photo-reel"]')!;
    expect(host.getAttribute("aria-hidden")).toBe("true");
    for (const p of PHOTO_REEL_PARTS) expect(part(p), p).not.toBeNull();
    // 4 kép: az alaplap, a két perem kétszer (hátsó + első), a két NAB-agy
    const imgs = [...host.querySelectorAll("img")];
    expect(imgs.length).toBe(1 + 4 + 2);
    for (const img of imgs) {
      expect(img.getAttribute("alt")).toBe("");
      expect(img.getAttribute("src") ?? "").not.toBe("");
    }
    // orsónként árnyék-, hátsó és első sík, mind 2D matrix (3D-s transzformáció gyorsítás nélkül elcsúszna)
    const planes = [...host.querySelectorAll<HTMLElement>(".an-photo-plane")];
    expect(planes.length).toBe(6);
    for (const pl of planes) expect(pl.style.transform).toMatch(/^matrix\(/);
    // a forgó perem a saját orsója síkjában van, a sík tengelye az álló agysapka közepe
    [PHOTO_REEL_CALIBRATION.hubCaps.left, PHOTO_REEL_CALIBRATION.hubCaps.right].forEach((cap, i) => {
      const front = host.querySelector<HTMLElement>(`[data-plane="front${i}"]`)!;
      expect(front.querySelector(`[data-part="rot${i}"]`)).not.toBeNull();
      expect(host.querySelector(`[data-plane="rear${i}"] [data-part="rearrot${i}"]`)).not.toBeNull();
      expect(host.querySelector(`[data-plane="rear${i}"] [data-part="pack${i}"]`)).not.toBeNull();
      const m = front.style.transform.slice(7, -1).split(",").map(Number);
      expect(Math.hypot(m[4]! - cap.x - cap.width / 2, m[5]! - cap.y - cap.height / 2), `orsó ${i}`).toBeLessThan(1.5);
    });
    // V0: a rajzon nincs vezérlő
    expect(drawing.querySelectorAll("button, input, a, [role='button'], [role='slider'], [tabindex]").length).toBe(0);
  });

  it("forgó elemeken nincs filter és mask (sem elem, sem stílus, sem CSS-szabály); a will-change csak forgás közben él (R7)", () => {
    act(() => root.render(<AnalogStage />));
    runFrames(60);
    const drawing = q('[data-testid="analog-drawing"]')!;
    expect(drawing.querySelectorAll("mask, filter, clipPath").length).toBe(0);
    for (const name of PHOTO_REEL_ROTATING_PARTS) {
      const el = part(name) as HTMLElement;
      for (const e of [el, ...el.querySelectorAll<HTMLElement>("*")]) {
        expect(e.style.filter, name).toBe("");
        expect(e.getAttribute("style") ?? "", name).not.toMatch(/filter|mask/);
      }
      expect(el.style.willChange, `${name} forgás közben`).toBe("transform");
    }
    const css = fs.readFileSync(path.resolve(GUI5, "src/styles/analog.css"), "utf8");
    const photoRules = [...css.matchAll(/\.an-photo-[\w-]+[^{]*\{[^}]*\}/g)].map((m) => m[0]);
    expect(photoRules.length).toBeGreaterThan(5);
    for (const r of photoRules) expect(r).not.toMatch(/\bfilter\s*:|\bmask\b/);
    // szünet: a forgás leáll, a will-change lekerül, a szög nem változik tovább
    setMedia({ playing: false });
    runFrames(600);
    const a = deg("rot0");
    runFrames(30);
    expect(deg("rot0")).toBe(a);
    for (const name of PHOTO_REEL_ROTATING_PARTS) expect((part(name) as HTMLElement).style.willChange, `${name} szünetben`).toBe("");
  });

  it("lejátszáskor a két orsó forog (a hátsó és az első perem együtt); a kisebb tekercs gyorsabban", () => {
    setMedia({ position: 90 });
    act(() => root.render(<AnalogStage />));
    runFrames(120);
    const a0 = deg("rot0");
    const a1 = deg("rot1");
    runFrames(30);
    const d0 = (a0 - deg("rot0") + 360) % 360;
    const d1 = (a1 - deg("rot1") + 360) % 360;
    expect(d0).toBeGreaterThan(1);
    expect(d0).toBeGreaterThan(d1); // p = 0,9: a bal tekercs a kisebb
    expect(part("rearrot0")?.style.transform).toBe(part("rot0")?.style.transform);
    expect(part("rearrot1")?.style.transform).toBe(part("rot1")?.style.transform);
  });

  it("a tekercs, a szalag és a számláló a valódi pozíciót követi", () => {
    act(() => root.render(<AnalogStage />));
    runFrames(5);
    const { r1, r2 } = reelRadii(0.3);
    expect(scale("pack0")).toBeCloseTo(photoPackRadius(r1) / PLANE.tapeMaxRadius, 3);
    expect(scale("pack1")).toBeCloseTo(photoPackRadius(r2) / PLANE.tapeMaxRadius, 3);
    expect(part("counter")?.textContent).toBe("0:30");
    const tape30 = part("tape")?.getAttribute("d");
    expect(part("tapehi")?.getAttribute("d")).toBe(tape30);
    setMedia({ position: 90 });
    runFrames(20);
    expect(scale("pack0")).toBeCloseTo(photoPackRadius(reelRadii(0.9).r1) / PLANE.tapeMaxRadius, 3);
    expect(part("tape")?.getAttribute("d")).not.toBe(tape30);
    expect(part("counter")?.textContent).toBe("1:30");
    expect(q('[data-testid="analog-readout"]')?.textContent).toBe("Pozíció 1:30 / 1:40");
  });

  it("a számláló pozíció nélkül „–:––”, órás hossznál „1:02:03” (formatClock)", () => {
    setMedia({ live: true, position: 0, duration: 0 });
    act(() => root.render(<AnalogStage />));
    runFrames(5);
    expect(part("counter")?.textContent).toBe("–:––");
    setMedia({ live: false, position: 3723, duration: 7200 });
    runFrames(20);
    expect(part("counter")?.textContent).toBe("1:02:03");
  });

  it("kevesebb mozgásnál nem forog, de a tekercs és a számláló a pozíciót mutatja", () => {
    reduced = true;
    act(() => root.render(<AnalogStage />));
    runFrames(5);
    const a = deg("rot0");
    runFrames(60);
    expect(deg("rot0")).toBe(a);
    expect((part("rot0") as HTMLElement).style.willChange).toBe("");
    expect(part("counter")?.textContent).toBe("0:30");
    expect(q('[data-testid="analog-caption"]')?.textContent).toContain("Kevesebb mozgás");
  });

  it("R22: a díszítő rétegek (szalagfény, számláló-derengés, vetett árnyék) `an-fx` osztályúak", () => {
    act(() => root.render(<AnalogStage />));
    const fx = [...container.querySelectorAll('[data-testid="analog-photo-reel"] .an-fx')];
    expect(fx.length).toBe(1 + 1 + 2);
    expect(part("tapehi")?.classList.contains("an-fx")).toBe(true);
    // a lényeges rétegek nem díszítők: Alacsony grafikán is látszanak
    for (const p of PHOTO_REEL_PARTS) expect(part(p)?.classList.contains("an-fx"), p).toBe(false);
  });

  it("stílusváltás oda-vissza: a Fém rajz visszajön, a mentett „photo” a magnónál megmarad", () => {
    act(() => root.render(<AnalogStage />));
    act(() => (q('[data-testid="btn-analog-style-metal"]') as HTMLButtonElement | null)?.click());
    expect(q('[data-testid="analog-photo-reel"]')).toBeNull();
    expect(q('[data-testid="analog-drawing"]')?.getAttribute("data-look")).toBe("metal");
    act(() => (q('[data-testid="btn-analog-style-photo"]') as HTMLButtonElement | null)?.click());
    expect(q('[data-testid="analog-photo-reel"]')).not.toBeNull();
    expect(JSON.parse(localStorage.getItem("aqulify_analog_styles")!).reel).toBe("photo");
  });

  it("a fotós forrásban nincs álszignál, saját hurok, gomb vagy bizonyítatlan szabványállítás", () => {
    for (const f of ["src/views/sound/analog/PhotoReelDrawing.tsx", "src/analog/photoReel.ts"]) {
      const src = fs.readFileSync(path.resolve(GUI5, f), "utf8");
      expect(src, f).not.toMatch(/meterSignal|AudioContext|requestAnimationFrame|onTogglePlay|onSeek|ANSI|WCAG|Calibrated|IEC 60268/);
    }
  });
});
