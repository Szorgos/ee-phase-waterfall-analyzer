/**
 * „Fotó – élő” (F3): a `photo` stílus normalizálása, gépenkénti kapuzása és fordítása.
 * A `photo` gomb csak akkor jelenhet meg, ha a gép fotókomponense kész (`PHOTO_READY_MACHINES`); a mentett `photo`
 * beállítás addig a gép alapstílusára esik vissza (nincs üres keret).
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import {
  ANALOG_MACHINES,
  ANALOG_STYLES,
  DEFAULT_ANALOG_STYLES,
  DRAWN_ANALOG_STYLES,
  DRAWN_VU_STYLES,
  isAnalogStyle,
  isAnalogStyleForMachine,
  isPhotoReady,
  loadAnalogStyles,
  PHOTO_READY_MACHINES,
  resolveAnalogStyle,
  STORAGE_ANALOG_STYLES,
  stylesForMachine,
  VU_STYLES,
} from "@/analog/analogSettings";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { AnalogStage } from "@/views/sound/AnalogStage";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const REPO = path.resolve(process.cwd(), "..");

describe("„Fotó – élő” stílus (F3): normalizálás és kapuzás", () => {
  beforeEach(() => localStorage.clear());

  it("a `photo` a teljes stíluskészletben benne van, a rajzolt stílusok és az alapértelmezések változatlanok", () => {
    expect(ANALOG_STYLES).toEqual(["metal", "wood", "line", "photo"]);
    expect(VU_STYLES).toEqual(["card", "metal", "wood", "line", "photo"]);
    expect(DRAWN_ANALOG_STYLES).toEqual(["metal", "wood", "line"]);
    expect(DRAWN_VU_STYLES).toEqual(["card", "metal", "wood", "line"]);
    expect(DEFAULT_ANALOG_STYLES).toEqual({ reel: "metal", tt: "metal", vu: "card", led: "card" });
    expect(isAnalogStyle("photo")).toBe(true);
    expect(isAnalogStyle("glass")).toBe(false);
  });

  it("F6: a magnó és a VU fotókomponense kész; a lemezjátszónál a `photo` még nem választható (F5 bővíti)", () => {
    expect(PHOTO_READY_MACHINES).toEqual(["reel", "vu"]);
    for (const m of ANALOG_MACHINES) {
      const ready = m === "reel" || m === "vu";
      expect(isPhotoReady(m), m).toBe(ready);
      expect(stylesForMachine(m).includes("photo"), m).toBe(ready);
      expect(isAnalogStyleForMachine(m, "photo"), m).toBe(ready);
    }
    // a meglévő választék bitre ugyanaz, a kész gépeknél a végén a „Fotó – élő”
    expect(stylesForMachine("reel")).toEqual(["metal", "wood", "line", "photo"]);
    expect(stylesForMachine("tt")).toEqual(["metal", "wood", "line"]);
    expect(stylesForMachine("vu")).toEqual(["card", "metal", "wood", "line", "photo"]);
    expect(stylesForMachine("led")).toEqual([]);
  });

  it("gépenként kapuz: csak a kész gépnél jelenik meg a `photo`, a többinél nem; a LED-sávnál soha", () => {
    expect(stylesForMachine("reel", ["reel"])).toEqual(["metal", "wood", "line", "photo"]);
    expect(stylesForMachine("tt", ["reel"])).toEqual(["metal", "wood", "line"]);
    expect(stylesForMachine("vu", ["reel"])).toEqual(["card", "metal", "wood", "line"]);
    expect(stylesForMachine("reel", [])).toEqual(["metal", "wood", "line"]);
    expect(stylesForMachine("vu", ["vu"])).toEqual(["card", "metal", "wood", "line", "photo"]);
    expect(stylesForMachine("tt", ["tt"])).toEqual(["metal", "wood", "line", "photo"]);
    expect(stylesForMachine("led", ["reel", "tt", "vu"])).toEqual([]);
    expect(isAnalogStyleForMachine("led", "photo", ["reel", "tt", "vu"])).toBe(false);
    expect(isPhotoReady("vu", ["reel"])).toBe(false);
    expect(isPhotoReady("reel", ["reel"])).toBe(true);
  });

  it("a mentett `photo` kész komponens nélkül a gép alapjára esik vissza (`metal`, VU-nál `card`); kész gépnél megmarad", () => {
    localStorage.setItem(STORAGE_ANALOG_STYLES, JSON.stringify({ reel: "photo", tt: "photo", vu: "photo", led: "photo" }));
    expect(loadAnalogStyles([])).toEqual({ reel: "metal", tt: "metal", vu: "card", led: "card" });
    // F6: a magnóé és a VU-é kész, a lemezjátszó még az alapjára esik
    expect(loadAnalogStyles()).toEqual({ reel: "photo", tt: "metal", vu: "photo", led: "card" });
    expect(loadAnalogStyles(["reel"])).toEqual({ reel: "photo", tt: "metal", vu: "card", led: "card" });
    expect(loadAnalogStyles(["reel", "tt", "vu"])).toEqual({ reel: "photo", tt: "photo", vu: "photo", led: "card" });
  });

  it("a meglévő mentett stílusok változatlanul visszatöltődnek; ismeretlen és sérült érték alapra esik", () => {
    localStorage.setItem(STORAGE_ANALOG_STYLES, JSON.stringify({ reel: "wood", tt: "line", vu: "metal", led: "card" }));
    expect(loadAnalogStyles()).toEqual({ reel: "wood", tt: "line", vu: "metal", led: "card" });
    localStorage.setItem(STORAGE_ANALOG_STYLES, JSON.stringify({ reel: "glass", tt: 3, vu: "card" }));
    expect(loadAnalogStyles()).toEqual({ reel: "metal", tt: "metal", vu: "card", led: "card" });
    localStorage.setItem(STORAGE_ANALOG_STYLES, "{nem json");
    expect(loadAnalogStyles()).toEqual(DEFAULT_ANALOG_STYLES);
  });

  it("resolveAnalogStyle: választható érték változatlan, minden más a gép alapstílusa", () => {
    expect(resolveAnalogStyle("reel", "line")).toBe("line");
    expect(resolveAnalogStyle("vu", "card")).toBe("card");
    expect(resolveAnalogStyle("reel", "card")).toBe("metal");
    expect(resolveAnalogStyle("reel", "photo")).toBe("photo");
    expect(resolveAnalogStyle("reel", "photo", [])).toBe("metal");
    expect(resolveAnalogStyle("tt", "photo")).toBe("metal");
    expect(resolveAnalogStyle("vu", "photo")).toBe("photo");
    expect(resolveAnalogStyle("vu", "photo", ["reel"])).toBe("card");
    expect(resolveAnalogStyle("vu", "photo", ["vu"])).toBe("photo");
    expect(resolveAnalogStyle("led", "metal")).toBe("card");
  });
});

describe("„Fotó – élő” stílus (F3): store és felület", () => {
  let container: HTMLDivElement;
  let root: Root;

  beforeAll(() => {
    const code = fs.readFileSync(path.join(REPO, "gui_i18n.js"), "utf8");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(code, sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  });

  beforeEach(() => {
    localStorage.clear();
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    vi.spyOn(wsSession, "subscribeSpectrum").mockImplementation(() => () => {});
    vi.spyOn(wsSession, "sendEngineMessage").mockReturnValue(true);
    vi.spyOn(window, "requestAnimationFrame").mockImplementation(() => 1);
    vi.spyOn(window, "cancelAnimationFrame").mockImplementation(() => {});
    useAppStore.setState({ lang: "hu", connectionPhase: "connected", occluded: false });
    useDspStore.setState({
      stageMode: "analog",
      analogMachine: "reel",
      analogStyles: { ...DEFAULT_ANALOG_STYLES },
    });
    usePlayerStore.setState({ media: { ...usePlayerStore.getState().media, available: false } });
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    vi.restoreAllMocks();
  });

  const q = (sel: string) => container.querySelector(sel);

  it("a store nem fogad el `photo`-t kész komponens nélküli gépre (tt, led); a magnónál és a VU-nál elfogadja és menti", () => {
    useDspStore.getState().setAnalogStyle("tt", "wood");
    const saved = localStorage.getItem(STORAGE_ANALOG_STYLES);
    expect(JSON.parse(saved!)).toEqual({ reel: "metal", tt: "wood", vu: "card", led: "card" });
    for (const m of ["tt", "led"] as const) {
      useDspStore.getState().setAnalogStyle(m, "photo");
      expect(useDspStore.getState().analogStyles[m], m).not.toBe("photo");
    }
    expect(localStorage.getItem(STORAGE_ANALOG_STYLES)).toBe(saved);
    useDspStore.getState().setAnalogStyle("reel", "photo");
    useDspStore.getState().setAnalogStyle("vu", "photo");
    expect(useDspStore.getState().analogStyles.reel).toBe("photo");
    expect(useDspStore.getState().analogStyles.vu).toBe("photo");
    expect(JSON.parse(localStorage.getItem(STORAGE_ANALOG_STYLES)!)).toEqual({ reel: "photo", tt: "wood", vu: "photo", led: "card" });
  });

  it("a stílusválasztóban a magnónál és a VU-nál van `photo` gomb („Fotó – élő”), a lemezjátszónál nincs; a meglévők mindenhol ott vannak", () => {
    act(() => root.render(<AnalogStage />));
    for (const m of ["reel", "tt", "vu"] as const) {
      act(() => useDspStore.getState().setAnalogMachine(m));
      const btn = q('[data-testid="btn-analog-style-photo"]');
      if (m !== "tt") expect(btn?.textContent, m).toBe("Fotó – élő");
      else expect(btn, m).toBeNull();
      for (const s of stylesForMachine(m)) expect(q(`[data-testid="btn-analog-style-${s}"]`), `${m}/${s}`).not.toBeNull();
    }
  });

  it("ha a `photo` olyan gépnél kerül az állapotba, amelynek még nincs kész komponense, a gép alaprajza látszik (nincs üres keret)", () => {
    useDspStore.setState({ analogStyles: { reel: "photo", tt: "photo", vu: "photo", led: "card" } });
    act(() => root.render(<AnalogStage />));
    for (const [m, base] of [["tt", "metal"]] as const) {
      act(() => useDspStore.getState().setAnalogMachine(m));
      const drawing = q('[data-testid="analog-drawing"]')!;
      expect(drawing.getAttribute("data-look"), m).toBe(base);
      expect(q('[data-testid="analog-stage"]')?.getAttribute("data-style"), m).toBe(base);
      expect(drawing.querySelectorAll("svg").length, m).toBeGreaterThan(0);
      expect(q(`[data-testid="btn-analog-style-${base}"]`)?.getAttribute("aria-pressed"), m).toBe("true");
      // a rajz neve a valódi (alap)stílust mondja, nem a „Fotó – élő”-t
      expect(drawing.getAttribute("aria-label"), m).not.toContain("Fotó");
    }
  });

  it("fordítás: `analog.style.photo` magyarul „Fotó – élő”, angolul „Photo – live” (a generált gui_i18n.js-ből)", () => {
    expect(translate("hu", "analog.style.photo")).toBe("Fotó – élő");
    expect(translate("en", "analog.style.photo")).toBe("Photo – live");
    expect(translate("de", "analog.style.photo")).toBe("Photo – live");
  });
});

describe("„Fotó – élő” stílus (F3): fordítási források", () => {
  it("a kulcs minden nyelvi forrásban megvan: hu „Fotó – élő”, a többi az angol helyőrző", () => {
    const dir = path.join(REPO, "i18n", "gui");
    const files = fs.readdirSync(dir).filter((f) => f.endsWith(".json"));
    expect(files.length).toBeGreaterThanOrEqual(23);
    for (const f of files) {
      const dict = JSON.parse(fs.readFileSync(path.join(dir, f), "utf8")) as Record<string, string>;
      expect(dict["analog.style.photo"], f).toBe(f === "hu.json" ? "Fotó – élő" : "Photo – live");
    }
  });
});
