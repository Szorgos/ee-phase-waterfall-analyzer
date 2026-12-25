/**
 * Élő 3D/2D vízesés teljes képernyős módjának tesztjei:
 * - belépés és kilépés minden módon (gomb, F11, aether-fullscreen-enter, dupla kattintás, Esc, Kilépés,
 *   fullscreenchange, aether-fullscreen-exit);
 * - fókusz visszatérése kilépéskor a belépő gombra;
 * - egyszerre egyetlen WebGL-környezet, előzmény megőrzése belépéskor/kilépéskor, teljes felszabadítás;
 * - nincs maradék eseményfigyelő vagy rAF hurok;
 * - nagy kijelzők belső felbontáskorlátja (`wfRenderPixelRatio`);
 * - 2D szint teljes képernyőn, 0–24 kHz rögzített frekvenciatengely, takarás kezelése.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { WaterfallCanvas, WF_FREQ_RANGE, wfRenderPixelRatio } from "@/views/sound/WaterfallCanvas";
import type { SpectrumMessage } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const GUI5 = process.cwd();

/** Hamis three.js: számolja az élő WebGLRenderer példányokat, a felszabadításokat és a renderelt csúcsmagasságokat. */
function makeFakeThree() {
  const log = {
    created: 0,
    disposed: 0,
    lost: 0,
    active: 0,
    maxActive: 0,
    renders: 0,
    pixelRatios: [] as number[],
    sizes: [] as Array<[number, number]>,
    maxYPerRender: [] as number[],
  };

  class Color {
    r = 0.05;
    g = 0.06;
    b = 0.08;
    constructor(_c?: unknown) {}
  }

  class Vector3 {
    x = 0;
    y = 0;
    z = 0;
    set(x: number, y: number, z: number) {
      this.x = x;
      this.y = y;
      this.z = z;
      return this;
    }
    project(_cam: unknown) {
      this.x = Math.max(-1, Math.min(1, this.x / 40));
      this.y = Math.max(-1, Math.min(1, this.y / 20));
      return this;
    }
  }

  class Matrix4 {
    set() {
      return this;
    }
    premultiply() {
      return this;
    }
    copy() {
      return this;
    }
    invert() {
      return this;
    }
  }

  class BufferAttribute {
    needsUpdate = false;
    count: number;
    constructor(
      public array: Float32Array,
      public itemSize: number
    ) {
      this.count = array.length / itemSize;
    }
  }

  class BufferGeometry {
    attributes: Record<string, BufferAttribute> = {};
    setAttribute(name: string, attr: BufferAttribute) {
      this.attributes[name] = attr;
    }
    setIndex(_idx: number[]) {}
    rotateX(_a: number) {}
    dispose() {}
  }

  class PlaneGeometry extends BufferGeometry {
    constructor(_w: number, _h: number, segX: number, segY: number) {
      super();
      const count = (segX + 1) * (segY + 1);
      this.setAttribute("position", new BufferAttribute(new Float32Array(count * 3), 3));
    }
  }

  class Material {
    opacity = 0.22;
    dispose() {}
  }

  class Mesh {
    frustumCulled = true;
    visible = true;
    constructor(
      public geometry: BufferGeometry,
      public material: Material
    ) {}
  }

  class Scene {
    background: Color | null = null;
    children: unknown[] = [];
    add(o: unknown) {
      this.children.push(o);
    }
    remove(o: unknown) {
      this.children = this.children.filter((c) => c !== o);
    }
  }

  class PerspectiveCamera {
    position = new Vector3();
    projectionMatrix = new Matrix4();
    projectionMatrixInverse = new Matrix4();
    aspect = 1;
    lookAt() {}
    updateProjectionMatrix() {}
    updateMatrixWorld() {}
  }

  class WebGLRenderer {
    private pr = 1;
    constructor(_opts: { canvas: HTMLCanvasElement; antialias?: boolean }) {
      log.created++;
      log.active++;
      if (log.active > log.maxActive) log.maxActive = log.active;
    }
    setPixelRatio(r: number) {
      this.pr = r;
      log.pixelRatios.push(r);
    }
    getPixelRatio() {
      return this.pr;
    }
    setSize(w: number, h: number) {
      log.sizes.push([w, h]);
    }
    render(scene: Scene) {
      log.renders++;
      let maxY = 0;
      for (const ch of scene.children) {
        if (ch instanceof Mesh && ch.geometry instanceof PlaneGeometry) {
          const pos = ch.geometry.attributes.position?.array;
          if (pos) {
            for (let i = 1; i < pos.length; i += 3) {
              if (pos[i]! > maxY) maxY = pos[i]!;
            }
          }
        }
      }
      log.maxYPerRender.push(maxY);
    }
    dispose() {
      log.disposed++;
      log.active = Math.max(0, log.active - 1);
    }
    forceContextLoss() {
      log.lost++;
    }
  }

  return {
    T: {
      DoubleSide: 2,
      Color,
      Vector3,
      Matrix4,
      BufferAttribute,
      Float32BufferAttribute: BufferAttribute,
      BufferGeometry,
      PlaneGeometry,
      MeshBasicMaterial: Material,
      LineBasicMaterial: Material,
      Mesh,
      LineSegments: Mesh,
      Scene,
      PerspectiveCamera,
      WebGLRenderer,
    },
    log,
  };
}

describe("wfRenderPixelRatio: belső felbontáskorlát nagy kijelzőkön", () => {
  it("rendes ablakban követi a szint skáláját, 2560×1440 és 3840×2160 kijelzőn nem nő korlátlanul", () => {
    // Rendes nézet (900×400, dpr=1)
    expect(wfRenderPixelRatio(900, 400, 1, 2)).toBeCloseTo(0.75, 5);
    expect(wfRenderPixelRatio(900, 400, 1, 3)).toBeCloseTo(1, 5);
    expect(wfRenderPixelRatio(900, 400, 1, 4)).toBeCloseTo(2, 5);

    // 2560×1440 (dpr=1 és dpr=2)
    for (const dpr of [1, 2]) {
      const r2 = wfRenderPixelRatio(2560, 1440, dpr, 2);
      const r3 = wfRenderPixelRatio(2560, 1440, dpr, 3);
      const r4 = wfRenderPixelRatio(2560, 1440, dpr, 4);
      expect(2560 * r2 * 1440 * r2).toBeLessThanOrEqual(1920 * 1080 + 1);
      expect(2560 * r3 * 1440 * r3).toBeLessThanOrEqual(2560 * 1440 + 1);
      expect(2560 * r4 * 1440 * r4).toBeLessThanOrEqual(3840 * 2160 + 1);
    }

    // 3840×2160 (dpr=1 és dpr=2)
    for (const dpr of [1, 2]) {
      const r2 = wfRenderPixelRatio(3840, 2160, dpr, 2);
      const r3 = wfRenderPixelRatio(3840, 2160, dpr, 3);
      const r4 = wfRenderPixelRatio(3840, 2160, dpr, 4);
      expect(3840 * r2 * 2160 * r2).toBeLessThanOrEqual(1920 * 1080 + 1);
      expect(3840 * r3 * 2160 * r3).toBeLessThanOrEqual(2560 * 1440 + 1);
      expect(3840 * r4 * 2160 * r4).toBeLessThanOrEqual(3840 * 2160 + 1);
    }
  });
});

describe("Vízesés teljes képernyős mód", () => {
  let container: HTMLDivElement;
  let root: Root;
  let rafCallbacks: Map<number, FrameRequestCallback>;
  let nextRafId: number;
  let now: number;
  let specListeners: Set<(m: SpectrumMessage) => void>;

  beforeAll(() => {
    const code = fs.readFileSync(path.resolve(GUI5, "../gui_i18n.js"), "utf8");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(code, sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;

    // jsdom-ban a 2D canvas getContext null-t ad; egyszerű hamis kontextus a 2D skála és 2D szint rajzolásához
    const ctx = new Proxy(
      {
        measureText: (s: string) => ({ width: s.length * 6 }),
        createLinearGradient: () => ({ addColorStop: () => {} }),
      } as Record<string, unknown>,
      {
        get: (t, p) => (p in t ? t[p as string] : () => undefined),
        set: (t, p, v) => {
          t[p as string] = v;
          return true;
        },
      }
    );
    HTMLCanvasElement.prototype.getContext = (() => ctx) as unknown as HTMLCanvasElement["getContext"];
    Object.defineProperty(HTMLElement.prototype, "clientWidth", { configurable: true, get: () => 1280 });
    Object.defineProperty(HTMLElement.prototype, "clientHeight", { configurable: true, get: () => 720 });
  });

  beforeEach(() => {
    localStorage.clear();
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    rafCallbacks = new Map();
    nextRafId = 1;
    now = 20_000;
    specListeners = new Set();

    vi.spyOn(wsSession, "subscribeSpectrum").mockImplementation((l: (m: SpectrumMessage) => void) => {
      specListeners.add(l);
      return () => specListeners.delete(l);
    });
    vi.spyOn(wsSession, "getLastSpectrum").mockReturnValue(null);
    vi.spyOn(wsSession, "sendEngineMessage").mockReturnValue(true);
    vi.spyOn(window, "requestAnimationFrame").mockImplementation((cb) => {
      const id = nextRafId++;
      rafCallbacks.set(id, cb);
      return id;
    });
    vi.spyOn(window, "cancelAnimationFrame").mockImplementation((id) => {
      rafCallbacks.delete(id);
    });
    vi.spyOn(performance, "now").mockImplementation(() => now);

    useAppStore.setState({ lang: "hu", connectionPhase: "connected", occluded: false, activeView: "sound", gfxMode: "full" });
    useDspStore.setState({
      stageMode: "waterfall",
      wfOn: true,
      wfLevel: 3,
      wfFlowUp: false,
      wfTimeSteps: 60,
      wfCamera: "iso",
      wfKeystone: 0,
      wfFade: 100,
    });
    usePlayerStore.setState({
      volumeAvailable: true,
      volumeLevel: 0.7,
      volumeMuted: false,
      media: {
        ...usePlayerStore.getState().media,
        available: true,
        live: false,
        playing: true,
        title: "Teszt szám",
        artist: "Teszt előadó",
        position: 42,
        positionAtMs: Date.now(),
        duration: 210,
        can: { play: true, pause: true, next: true, previous: true, seek: true },
      },
    });
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    delete window.THREE;
    vi.restoreAllMocks();
  });

  const q = (id: string) => document.querySelector<HTMLElement>(`[data-testid="${id}"]`);

  function runFrames(count: number) {
    for (let i = 0; i < count; i++) {
      const entries = [...rafCallbacks.entries()];
      if (entries.length === 0) break;
      rafCallbacks.clear();
      now += 20;
      for (const [, cb] of entries) {
        act(() => cb(now));
      }
    }
  }

  function pushSpectrum(level = 0.75) {
    const levels = Array.from({ length: 128 }, (_, i) => (i > 10 && i < 110 ? level : 0.1));
    for (const l of specListeners) {
      act(() => l({ type: "spectrum", levels, f0: 200 } as SpectrumMessage));
    }
  }

  it("belépés és kilépés minden módon: gomb, F11, aether-fullscreen-enter, dupla kattintás, Esc, fullscreenchange, aether-fullscreen-exit", () => {
    const fake = makeFakeThree();
    window.THREE = fake.T as never;

    act(() => root.render(<WaterfallCanvas />));
    expect(q("waterfall-fullscreen")).toBeNull();
    expect(WF_FREQ_RANGE).toBe("0-24k");

    // 1. Gomb → Kilépés gomb (fókusz visszatér a belépő gombra)
    const enterBtn = q("btn-wf-fullscreen") as HTMLButtonElement;
    expect(enterBtn).not.toBeNull();
    act(() => enterBtn.click());
    const dlg = q("waterfall-fullscreen")!;
    expect(dlg).not.toBeNull();
    expect(dlg.getAttribute("role")).toBe("dialog");
    expect(dlg.getAttribute("aria-modal")).toBe("true");
    expect(dlg.getAttribute("aria-label")).toBe("Vízesés teljes képernyőn");
    // Eszközsor elemei nincsenek a teljes képernyős dialóguson belül, de a vezérlősáv és a 0–24 kHz színpad igen
    expect(dlg.querySelector('[data-testid="select-wf-level"]')).toBeNull();
    expect(dlg.querySelector('[data-testid="wf-fs-bar"]')).not.toBeNull();
    expect(q("waterfall-fs-stage")?.dataset.freqMin).toBe("0");
    expect(q("waterfall-fs-stage")?.dataset.freqMax).toBe("24000");

    act(() => q("btn-wf-fs-exit")!.click());
    expect(q("waterfall-fullscreen")).toBeNull();
    expect(document.activeElement).toBe(enterBtn);

    // 2. F11 → Escape
    act(() => window.dispatchEvent(new KeyboardEvent("keydown", { key: "F11", bubbles: true })));
    expect(q("waterfall-fullscreen")).not.toBeNull();
    act(() => window.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape", bubbles: true })));
    expect(q("waterfall-fullscreen")).toBeNull();
    expect(document.activeElement).toBe(enterBtn);

    // 3. F11 → F11
    act(() => window.dispatchEvent(new KeyboardEvent("keydown", { key: "F11", bubbles: true })));
    expect(q("waterfall-fullscreen")).not.toBeNull();
    act(() => window.dispatchEvent(new KeyboardEvent("keydown", { key: "F11", bubbles: true })));
    expect(q("waterfall-fullscreen")).toBeNull();

    // 4. Natív ablak F11: aether-fullscreen-enter → aether-fullscreen-exit
    act(() => void window.dispatchEvent(new Event("aether-fullscreen-enter")));
    expect(q("waterfall-fullscreen")).not.toBeNull();
    act(() => void window.dispatchEvent(new Event("aether-fullscreen-exit")));
    expect(q("waterfall-fullscreen")).toBeNull();

    // 5. Dupla kattintás a rajzon → dupla kattintás a teljes képernyős rajzon
    act(() => q("waterfall-canvas-host")!.dispatchEvent(new MouseEvent("dblclick", { bubbles: true })));
    expect(q("waterfall-fullscreen")).not.toBeNull();
    act(() => q("waterfall-fs-stage")!.dispatchEvent(new MouseEvent("dblclick", { bubbles: true })));
    expect(q("waterfall-fullscreen")).toBeNull();

    // 6. Rendszer-kilépés: fullscreenchange
    act(() => enterBtn.click());
    expect(q("waterfall-fullscreen")).not.toBeNull();
    act(() => void document.dispatchEvent(new Event("fullscreenchange")));
    expect(q("waterfall-fullscreen")).toBeNull();
  });

  it("egyszerre egyetlen WebGL-környezet él, az előzmény belépéskor és kilépéskor is megmarad, unmountkor minden felszabadul", () => {
    const fake = makeFakeThree();
    window.THREE = fake.T as never;

    act(() => root.render(<WaterfallCanvas />));
    expect(fake.log.active).toBe(1);
    expect(fake.log.maxActive).toBe(1);
    expect(document.querySelectorAll('[data-testid="waterfall-3d-canvas"]')).toHaveLength(1);

    // Spektrum betöltése és néhány képkocka rajzolása (előzmény felépül)
    pushSpectrum(0.8);
    runFrames(4);
    expect(fake.log.maxYPerRender.at(-1)!).toBeGreaterThan(2);

    // Belépés teljes képernyőbe: előbb felszabadul a régi, csak 1 WebGLRenderer és 1 vászon létezik
    act(() => q("btn-wf-fullscreen")!.click());
    expect(fake.log.active).toBe(1);
    expect(fake.log.maxActive).toBe(1);
    expect(fake.log.lost).toBe(1);
    expect(document.querySelectorAll('[data-testid="waterfall-3d-canvas"]')).toHaveLength(1);

    // Új spektrum nélkül is az első teljes képernyős rajzoláson megvan az előzmény!
    const rendersBefore = fake.log.renders;
    runFrames(2);
    expect(fake.log.renders).toBeGreaterThan(rendersBefore);
    expect(fake.log.maxYPerRender.at(-1)!).toBeGreaterThan(1);

    // Kilépés vissza a rendes nézetbe: továbbra is csak 1 WebGLRenderer és az előzmény megmarad
    act(() => q("btn-wf-fs-exit")!.click());
    expect(fake.log.active).toBe(1);
    expect(fake.log.maxActive).toBe(1);
    expect(fake.log.lost).toBe(2);
    expect(document.querySelectorAll('[data-testid="waterfall-3d-canvas"]')).toHaveLength(1);
    runFrames(2);
    expect(fake.log.maxYPerRender.at(-1)!).toBeGreaterThan(0.5);

    // Teljes unmount: minden WebGL-erőforrás és hurok felszabadul
    act(() => root.unmount());
    expect(fake.log.active).toBe(0);
    expect(fake.log.disposed).toBe(fake.log.created);
    expect(fake.log.lost).toBe(fake.log.created);
    expect(rafCallbacks.size).toBe(0);
  });

  it("nincs maradék eseményfigyelő kilépés és unmount után, takarásnál a hurok megáll", () => {
    const fake = makeFakeThree();
    window.THREE = fake.T as never;

    const tracked = new Set(["keydown", "aether-fullscreen-enter", "aether-fullscreen-exit", "fullscreenchange", "visibilitychange"]);
    let winCount = 0;
    let docCount = 0;
    const origWinAdd = window.addEventListener.bind(window);
    const origWinRem = window.removeEventListener.bind(window);
    const origDocAdd = document.addEventListener.bind(document);
    const origDocRem = document.removeEventListener.bind(document);

    vi.spyOn(window, "addEventListener").mockImplementation((type, listener, opts) => {
      if (tracked.has(type)) winCount++;
      return origWinAdd(type, listener, opts);
    });
    vi.spyOn(window, "removeEventListener").mockImplementation((type, listener, opts) => {
      if (tracked.has(type)) winCount--;
      return origWinRem(type, listener, opts);
    });
    vi.spyOn(document, "addEventListener").mockImplementation((type, listener, opts) => {
      if (tracked.has(type)) docCount++;
      return origDocAdd(type, listener, opts);
    });
    vi.spyOn(document, "removeEventListener").mockImplementation((type, listener, opts) => {
      if (tracked.has(type)) docCount--;
      return origDocRem(type, listener, opts);
    });

    act(() => root.render(<WaterfallCanvas />));
    const baseWin = winCount;
    const baseDoc = docCount;

    // Belépés teljes képernyőre, majd takarás (occluded: true) megállítja a rAF ciklust
    act(() => q("btn-wf-fullscreen")!.click());
    act(() => useAppStore.setState({ occluded: true }));
    runFrames(2);
    expect(rafCallbacks.size).toBe(0);

    // Kilépés után pontosan a rendes nézet figyelői maradnak
    act(() => q("btn-wf-fs-exit")!.click());
    expect(winCount).toBe(baseWin);
    expect(docCount).toBe(baseDoc);

    // Unmount után egyetlen figyelő és spektrum-feliratkozás sem marad
    act(() => root.unmount());
    expect(winCount).toBe(0);
    expect(docCount).toBe(0);
    expect(specListeners.size).toBe(0);
    expect(rafCallbacks.size).toBe(0);
  });

  it("2D szinten is megnyitható teljes képernyőn, kikapcsolt vizualizációnál nem", () => {
    const fake = makeFakeThree();
    window.THREE = fake.T as never;
    useDspStore.setState({ wfLevel: 1 });

    act(() => root.render(<WaterfallCanvas />));
    act(() => q("btn-wf-fullscreen")!.click());
    expect(q("waterfall-fullscreen")).not.toBeNull();
    expect(q("waterfall-2d-canvas")?.classList.contains("hidden")).toBe(false);
    expect(q("waterfall-3d-canvas")?.classList.contains("hidden")).toBe(true);

    // Ha kikapcsoljuk a vizualizációt, a teljes képernyő bezárul és a gomb eltűnik
    act(() => useDspStore.setState({ wfOn: false }));
    expect(q("waterfall-fullscreen")).toBeNull();
    expect(q("btn-wf-fullscreen")).toBeNull();
    act(() => window.dispatchEvent(new KeyboardEvent("keydown", { key: "F11", bubbles: true })));
    expect(q("waterfall-fullscreen")).toBeNull();
  });
});
