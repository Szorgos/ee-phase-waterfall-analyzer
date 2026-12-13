import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import {
  STORAGE_GFX,
  applyGfxToDocument,
  enterAnimationAllowed,
  isWebKitGtk,
  resolveGfx,
  themeCircleAllowed,
} from "@/utils/hostEnv";
import { ENTER_MAX_CARDS, runStaggerEnter } from "@/utils/staggerEnter";

/**
 * 1. lépés viselkedési tesztjei (terv-v3-megvalositas.md 5. pont): grafikasorrend, WebKitGTK-szabály a mért UA-kkal,
 * belépő csak ott, ahol szabad.
 */

// Mért UA-k (meres/nyers-wsl/*.jsonl, „Mérés: WebKitGTK vs Chromium” munkamenet)
const UA_WEBKITGTK =
  "Mozilla/5.0 (X11; Ubuntu; Linux x86_64) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/60.5 Safari/605.1.15";
const UA_CHROMIUM =
  "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36";
// Szerkezetükben jellemző UA-k (nem a gépen mérve)
const UA_EPIPHANY =
  "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/17.0 Safari/605.1.15 Epiphany/605.1.15";
const UA_WEBVIEW2 =
  "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36 Edg/131.0.0.0";
const UA_MAC_WK = "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 (KHTML, like Gecko)";
const UA_ANDROID =
  "Mozilla/5.0 (Linux; Android 14; Pixel 7) AppleWebKit/537.36 (KHTML, like Gecko) Version/4.0 Chrome/131.0.0.0 Mobile Safari/537.36";

function setReducedMotion(on: boolean) {
  window.matchMedia = vi.fn().mockImplementation((q: string) => ({
    matches: on && q.includes("prefers-reduced-motion"),
    media: q,
    addEventListener() {},
    removeEventListener() {},
  })) as unknown as typeof window.matchMedia;
}

describe("Alacsony grafika (R22): sorrend és dokumentum-attribútum", () => {
  beforeEach(() => {
    localStorage.clear();
    delete window.__aqDefaults;
  });

  it("mentett választás > telepítő alapértéke > Teljes", () => {
    expect(resolveGfx()).toEqual({ mode: "full", source: "default" });

    window.__aqDefaults = { graphics: "low" };
    expect(resolveGfx()).toEqual({ mode: "low", source: "installer" });

    localStorage.setItem(STORAGE_GFX, "full");
    expect(resolveGfx()).toEqual({ mode: "full", source: "user" });

    localStorage.setItem(STORAGE_GFX, "low");
    delete window.__aqDefaults;
    expect(resolveGfx()).toEqual({ mode: "low", source: "user" });
  });

  it("érvénytelen mentett vagy telepítői érték esetén Teljes", () => {
    localStorage.setItem(STORAGE_GFX, "turbo");
    window.__aqDefaults = { graphics: "ultra" };
    expect(resolveGfx()).toEqual({ mode: "full", source: "default" });
  });

  it("a data-gfx attribútum a <html>-re kerül", () => {
    applyGfxToDocument("low");
    expect(document.documentElement.getAttribute("data-gfx")).toBe("low");
    applyGfxToDocument("full");
    expect(document.documentElement.getAttribute("data-gfx")).toBe("full");
  });
});

describe("isWebKitGtk(): a mért UA-kkal", () => {
  it("egyezik: WebKitGTK (Aqulify Linux-ablak, WSL-ben mérve) és Epiphany", () => {
    expect(isWebKitGtk(UA_WEBKITGTK)).toBe(true);
    expect(isWebKitGtk(UA_EPIPHANY)).toBe(true);
  });

  it("nem egyezik: Chromium, WebView2 (Edg/), macOS WKWebView, Android", () => {
    expect(isWebKitGtk(UA_CHROMIUM)).toBe(false);
    expect(isWebKitGtk(UA_WEBVIEW2)).toBe(false);
    expect(isWebKitGtk(UA_MAC_WK)).toBe(false);
    expect(isWebKitGtk(UA_ANDROID)).toBe(false);
  });
});

describe("Lépcsős belépés: csak ott fut, ahol szabad (DESIGN.md 3.1)", () => {
  const origMM = window.matchMedia;
  let stage: HTMLElement;
  let animate: ReturnType<typeof vi.fn>;

  beforeEach(() => {
    applyGfxToDocument("full");
    setReducedMotion(false);
    stage = document.createElement("main");
    for (let i = 0; i < 9; i++) {
      const c = document.createElement("section");
      c.className = "aq-card";
      stage.appendChild(c);
    }
    document.body.appendChild(stage);
    animate = vi.fn();
    (HTMLElement.prototype as unknown as { animate: unknown }).animate = animate;
  });

  afterEach(() => {
    stage.remove();
    window.matchMedia = origMM;
    delete (HTMLElement.prototype as unknown as { animate?: unknown }).animate;
    applyGfxToDocument("full");
  });

  it("Chromiumban legfeljebb 6 kártyán fut, lépcsőzve; will-change nélkül", () => {
    expect(enterAnimationAllowed(UA_CHROMIUM)).toBe(true);
    expect(runStaggerEnter(stage, UA_CHROMIUM)).toBe(ENTER_MAX_CARDS);
    expect(animate).toHaveBeenCalledTimes(6);
    const delays = animate.mock.calls.map((c) => (c[1] as KeyframeAnimationOptions).delay);
    // jsdom-ban nincs betöltött CSS, ezért a tokenek alapértékei (--stagger 50 ms) érvényesek; a 7–9. kártya nem animál
    expect(delays).toEqual([0, 50, 100, 150, 200, 250]);
    for (const c of animate.mock.calls) {
      const frames = c[0] as Keyframe[];
      expect(Object.keys(frames[0]!).sort()).toEqual(["opacity", "transform"]);
    }
    expect(stage.querySelector("[style*='will-change']")).toBeNull();
  });

  it("WebKitGTK-n nincs belépő", () => {
    expect(enterAnimationAllowed(UA_WEBKITGTK)).toBe(false);
    expect(runStaggerEnter(stage, UA_WEBKITGTK)).toBe(0);
    expect(animate).not.toHaveBeenCalled();
  });

  it('alacsony grafikánál (data-gfx="low") nincs belépő', () => {
    applyGfxToDocument("low");
    expect(runStaggerEnter(stage, UA_CHROMIUM)).toBe(0);
    expect(animate).not.toHaveBeenCalled();
  });

  it("csökkentett mozgásnál nincs belépő", () => {
    setReducedMotion(true);
    expect(runStaggerEnter(stage, UA_CHROMIUM)).toBe(0);
    expect(animate).not.toHaveBeenCalled();
  });

  it("a kör alakú témaváltás sem fut WebKitGTK-n, alacsony grafikánál és View Transitions nélkül", () => {
    expect(themeCircleAllowed(UA_WEBKITGTK)).toBe(false);
    // jsdom-ban nincs startViewTransition
    expect(themeCircleAllowed(UA_CHROMIUM)).toBe(false);
    (document as unknown as { startViewTransition?: unknown }).startViewTransition = () => ({});
    expect(themeCircleAllowed(UA_CHROMIUM)).toBe(true);
    applyGfxToDocument("low");
    expect(themeCircleAllowed(UA_CHROMIUM)).toBe(false);
    delete (document as unknown as { startViewTransition?: unknown }).startViewTransition;
  });
});
