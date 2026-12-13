import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { InspektorShell } from "@/shell/inspektor/Shell";
import {
  DRAWER_BODY_H_ENTER,
  DRAWER_BODY_H_EXIT,
  INSPECTOR_DOCK_KEY,
  INSPECTOR_H_DEFAULT,
  INSPECTOR_H_KEY,
  INSPECTOR_H_MIN,
  INSPECTOR_W_DEFAULT,
  INSPECTOR_W_KEY,
  INSPECTOR_W_MIN,
  clampInspectorHeight,
  clampInspectorWidth,
  dockFromAltShiftKey,
  dockToVisualSide,
  inspectorMaxHeight,
  inspectorMaxWidth,
  nextLowHeightDrawer,
  readStoredDock,
  useInspectorDockStore,
  visualSideToDock,
} from "@/shell/inspektor/useInspectorDock";
import type { ShellNavItem } from "@/shell/types";
import { useAppStore } from "@/store/appStore";
import { applyGfxToDocument } from "@/utils/hostEnv";
import { GeneralTab } from "@/views/settings/GeneralTab";
import { buildSoundViewSlots } from "@/views/SoundView";

/**
 * V3 1b – Hangminőség-oszlop helye és mérete: viselkedési tesztek a valódi komponensekkel és hookokkal.
 */

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const NAV: readonly ShellNavItem[] = [
  { id: "sound", label: "Hangzás", shortcut: "Alt+1", icon: null },
  { id: "library", label: "Zenetár", shortcut: "Alt+2", icon: null },
  { id: "cover", label: "Most szól", shortcut: "Alt+3", icon: null },
  { id: "tools", label: "Eszközök", shortcut: "Alt+4", icon: null },
  { id: "settings", label: "Beállítások", shortcut: "Alt+5", icon: null },
];

type RoCallback = (entries: ResizeObserverEntry[], observer: ResizeObserver) => void;
const observedElements = new Map<Element, RoCallback>();

class ControlledResizeObserver {
  private readonly cb: RoCallback;
  constructor(cb: RoCallback) {
    this.cb = cb;
  }
  observe(el: Element) {
    observedElements.set(el, this.cb);
  }
  unobserve(el: Element) {
    observedElements.delete(el);
  }
  disconnect() {
    for (const [el, fn] of Array.from(observedElements.entries())) {
      if (fn === this.cb) observedElements.delete(el);
    }
  }
}

function triggerResize(el: Element, width: number, height: number) {
  const cb = observedElements.get(el);
  if (!cb) return;
  const entry = {
    target: el,
    contentRect: { width, height, top: 0, left: 0, right: width, bottom: height, x: 0, y: 0 },
  } as unknown as ResizeObserverEntry;
  cb([entry], {} as ResizeObserver);
}

function mockMatchMedia(opts: { narrow?: boolean; reducedMotion?: boolean } = {}) {
  window.matchMedia = vi.fn().mockImplementation((q: string) => ({
    matches:
      (Boolean(opts.narrow) && q.includes("max-width: 1179px")) ||
      (Boolean(opts.reducedMotion) && q.includes("prefers-reduced-motion")),
    media: q,
    addEventListener() {},
    removeEventListener() {},
    addListener() {},
    removeListener() {},
  })) as unknown as typeof window.matchMedia;
}

let container: HTMLDivElement;
let root: Root;
const origMatchMedia = window.matchMedia;
const origInnerWidth = window.innerWidth;
const origInnerHeight = window.innerHeight;
const origRO = globalThis.ResizeObserver;

beforeAll(() => {
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
});

beforeEach(() => {
  localStorage.clear();
  observedElements.clear();
  document.documentElement.dir = "ltr";
  document.documentElement.lang = "hu";
  applyGfxToDocument("full");
  useAppStore.getState().setLang("hu", false);
  Object.defineProperty(window, "innerWidth", { value: 1440, configurable: true, writable: true });
  Object.defineProperty(window, "innerHeight", { value: 900, configurable: true, writable: true });
  mockMatchMedia({ narrow: false, reducedMotion: false });
  (globalThis as unknown as { ResizeObserver: unknown }).ResizeObserver = ControlledResizeObserver;
  useInspectorDockStore.getState().reloadFromStorage();

  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(async () => {
  await act(async () => root.unmount());
  container.remove();
  document.documentElement.dir = "ltr";
  applyGfxToDocument("full");
  window.matchMedia = origMatchMedia;
  Object.defineProperty(window, "innerWidth", { value: origInnerWidth, configurable: true, writable: true });
  Object.defineProperty(window, "innerHeight", { value: origInnerHeight, configurable: true, writable: true });
  (globalThis as unknown as { ResizeObserver: unknown }).ResizeObserver = origRO;
});

function renderShell(overrides?: Partial<Parameters<typeof InspektorShell>[0]>) {
  return (
    <InspektorShell
      navItems={NAV}
      activeView="sound"
      onSelectView={() => {}}
      slots={{
        stage: <div data-testid="dummy-stage">Színpad</div>,
        inspector: <div data-testid="dummy-inspector">Inspektor tartalom</div>,
      }}
      topRight={<div />}
      playerBar={<div />}
      inspectorOpen={false}
      onToggleInspector={() => {}}
      onCloseInspector={() => {}}
      inspectorToggleLabel="Inspektor"
      mainNavAriaLabel="Fő navigáció"
      closeLabel="Bezárás"
      inspectorResizeLabel="Sáv szélessége"
      inspectorResizeHeightLabel="Sáv magassága"
      {...overrides}
    />
  );
}

describe("Mentés, visszatöltés és érvénytelen értékek", () => {
  it("érvénytelen vagy hiányzó dokk-értéknél end lesz; mentés és visszatöltés működik", () => {
    expect(readStoredDock()).toBe("end");
    localStorage.setItem(INSPECTOR_DOCK_KEY, "floating");
    expect(readStoredDock()).toBe("end");

    useInspectorDockStore.getState().setDock("start", true);
    expect(localStorage.getItem(INSPECTOR_DOCK_KEY)).toBe("start");
    expect(document.documentElement.getAttribute("data-dock")).toBe("start");

    useInspectorDockStore.getState().setDock("bottom", true);
    useInspectorDockStore.getState().setUserW(420, true);
    useInspectorDockStore.getState().setUserH(260, true);

    useInspectorDockStore.getState().reloadFromStorage();
    expect(useInspectorDockStore.getState().dock).toBe("bottom");
    expect(useInspectorDockStore.getState().userW).toBe(420);
    expect(useInspectorDockStore.getState().userH).toBe(260);
    expect(document.documentElement.getAttribute("data-dock")).toBe("bottom");

    // Alaphelyzet törli a helyet és mindkét méretet
    useInspectorDockStore.getState().resetAll();
    expect(localStorage.getItem(INSPECTOR_DOCK_KEY)).toBeNull();
    expect(localStorage.getItem(INSPECTOR_W_KEY)).toBeNull();
    expect(localStorage.getItem(INSPECTOR_H_KEY)).toBeNull();
    expect(useInspectorDockStore.getState().dock).toBe("end");
    expect(useInspectorDockStore.getState().userW).toBeNull();
    expect(useInspectorDockStore.getState().userH).toBeNull();
    expect(document.documentElement.getAttribute("data-dock")).toBe("end");
  });
});

describe("Méretkorlátok (szélesség és magasság)", () => {
  it("szélesség: 300 px – 50 % széles ablakban, 90 % fiókban", () => {
    Object.defineProperty(window, "innerWidth", { value: 1400, configurable: true, writable: true });
    expect(inspectorMaxWidth(false)).toBe(700);
    expect(clampInspectorWidth(200, false)).toBe(INSPECTOR_W_MIN);
    expect(clampInspectorWidth(900, false)).toBe(700);
    expect(clampInspectorWidth(410, false)).toBe(410);

    Object.defineProperty(window, "innerWidth", { value: 900, configurable: true, writable: true });
    expect(inspectorMaxWidth(true)).toBe(810);
    expect(clampInspectorWidth(850, true)).toBe(810);
  });

  it("magasság: 160 px – törzsterület 50%-a, de a színpad legalább 240 px marad", () => {
    // 800 px törzs: 50% = 400, 800-240 = 560 -> max 400
    expect(inspectorMaxHeight(800)).toBe(400);
    expect(clampInspectorHeight(100, 800)).toBe(INSPECTOR_H_MIN);
    expect(clampInspectorHeight(500, 800)).toBe(400);

    // 460 px törzs: 50% = 230, 460-240 = 220 -> a színpad 240 px-e korlátoz (max 220)
    expect(inspectorMaxHeight(460)).toBe(220);
    expect(clampInspectorHeight(230, 460)).toBe(220);

    // 360 px törzs: 360-240 = 120 < 160 -> minimum 160 marad
    expect(inspectorMaxHeight(360)).toBe(INSPECTOR_H_MIN);
  });
});

describe("Fiók-mód (< 1180 px és < 560 px hiszterézissel)", () => {
  it("hiszterézis függvény: 560 alatt be, 576 fölött ki", () => {
    expect(nextLowHeightDrawer(false, DRAWER_BODY_H_ENTER)).toBe(false);
    expect(nextLowHeightDrawer(false, DRAWER_BODY_H_ENTER - 1)).toBe(true);
    expect(nextLowHeightDrawer(true, DRAWER_BODY_H_ENTER)).toBe(true);
    expect(nextLowHeightDrawer(true, DRAWER_BODY_H_EXIT)).toBe(true);
    expect(nextLowHeightDrawer(true, DRAWER_BODY_H_EXIT + 1)).toBe(false);
    expect(nextLowHeightDrawer(false, 0)).toBe(false);
  });

  it("1180 px alatt fiók, a mentett hely megmarad de nem hat", async () => {
    useInspectorDockStore.getState().setDock("bottom", true);
    mockMatchMedia({ narrow: true });

    await act(async () => root.render(renderShell()));
    const shell = container.querySelector(".e2-shell")!;
    expect(shell.getAttribute("data-drawer")).toBe("true");
    // Mentett hely megmaradt
    expect(localStorage.getItem(INSPECTOR_DOCK_KEY)).toBe("bottom");
    // Fiók módban a resizer függőleges marad (nem vízszintes alsó elválasztó)
    const resizer = container.querySelector('[data-testid="inspector-resizer"]')!;
    expect(resizer.getAttribute("aria-orientation")).toBe("vertical");
  });

  it("560 px alatti törzsterületen a ResizeObserver hiszterézissel vált fiókba a .e2-body-t figyelve", async () => {
    await act(async () => root.render(renderShell()));
    const shell = container.querySelector(".e2-shell")!;
    const body = container.querySelector(".e2-body")!;
    expect(observedElements.has(body)).toBe(true);
    expect(shell.getAttribute("data-drawer")).toBe("false");

    await act(async () => triggerResize(body, 1400, 555));
    expect(shell.getAttribute("data-drawer")).toBe("true");
    expect(shell.getAttribute("data-drawer-low")).toBe("true");

    // 570 px-nél még fiókban marad (hiszterézis: 576 fölött lép ki)
    await act(async () => triggerResize(body, 1400, 570));
    expect(shell.getAttribute("data-drawer")).toBe("true");

    // 577 px-nél kilép fiók-módból
    await act(async () => triggerResize(body, 1400, 577));
    expect(shell.getAttribute("data-drawer")).toBe("false");
    expect(shell.getAttribute("data-drawer-low")).toBe("false");
  });
});

describe("Helyválasztó menü, billentyűk, fókusz és aria-live", () => {
  it("menü nyitás, rádiógombok (aria-checked), Escape változtatás nélkül zár, választás áthelyez és bejelent", async () => {
    await act(async () => root.render(renderShell()));
    const trigger = container.querySelector<HTMLButtonElement>('[data-testid="btn-inspector-dock"]')!;
    expect(trigger).not.toBeNull();

    // Menü megnyitása
    await act(async () => trigger.click());
    const menu = document.querySelector('[data-testid="inspector-dock-menu"]')!;
    expect(menu).not.toBeNull();
    expect(document.querySelector('[data-testid="inspector-dock-narrow-hint"]')?.textContent).toContain(
      "Keskeny ablakban fiókként nyílik"
    );

    const rightItem = document.querySelector<HTMLElement>('[data-testid="inspector-dock-right"]')!;
    const leftItem = document.querySelector<HTMLElement>('[data-testid="inspector-dock-left"]')!;
    const bottomItem = document.querySelector<HTMLElement>('[data-testid="inspector-dock-bottom"]')!;
    expect(rightItem.getAttribute("aria-checked")).toBe("true");
    expect(leftItem.getAttribute("aria-checked")).toBe("false");
    expect(bottomItem.getAttribute("aria-checked")).toBe("false");

    // Escape zárja a menüt a hely változtatása nélkül
    await act(async () => {
      menu.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape", bubbles: true }));
    });
    expect(useInspectorDockStore.getState().dock).toBe("end");
    expect(document.querySelector('[data-testid="inspector-dock-menu"]')).toBeNull();

    // Újranyitás és Balra választása
    await act(async () => trigger.click());
    const leftItem2 = document.querySelector<HTMLElement>('[data-testid="inspector-dock-left"]')!;
    await act(async () => leftItem2.click());
    expect(useInspectorDockStore.getState().dock).toBe("start");
    expect(document.documentElement.getAttribute("data-dock")).toBe("start");
    expect(container.querySelector('[data-testid="inspector-dock-live"]')?.textContent).toContain(
      "Oldalsáv: bal oldalon"
    );
    expect(document.activeElement).toBe(trigger);

    // Alaphelyzet törli a mentett értékeket
    await act(async () => useInspectorDockStore.getState().setUserW(450, true));
    await act(async () => trigger.click());
    const resetItem = document.querySelector<HTMLElement>('[data-testid="inspector-dock-reset"]')!;
    await act(async () => resetItem.click());
    expect(useInspectorDockStore.getState().dock).toBe("end");
    expect(localStorage.getItem(INSPECTOR_DOCK_KEY)).toBeNull();
    expect(localStorage.getItem(INSPECTOR_W_KEY)).toBeNull();
    expect(localStorage.getItem(INSPECTOR_H_KEY)).toBeNull();
  });

  it("Alt+Shift+nyíl működik a menügombon és a fogantyún, de szövegmezőben nem hat", async () => {
    await act(async () => root.render(renderShell()));
    const trigger = container.querySelector<HTMLButtonElement>('[data-testid="btn-inspector-dock"]')!;
    const resizer = container.querySelector<HTMLDivElement>('[data-testid="inspector-resizer"]')!;

    // Menügombon: Alt+Shift+← -> balra
    await act(async () => {
      trigger.focus();
      trigger.dispatchEvent(
        new KeyboardEvent("keydown", { key: "ArrowLeft", altKey: true, shiftKey: true, bubbles: true })
      );
    });
    expect(useInspectorDockStore.getState().dock).toBe("start");
    expect(document.activeElement).toBe(trigger);

    // Fogantyún: Alt+Shift+↓ -> alul
    await act(async () => {
      resizer.focus();
      resizer.dispatchEvent(
        new KeyboardEvent("keydown", { key: "ArrowDown", altKey: true, shiftKey: true, bubbles: true })
      );
    });
    expect(useInspectorDockStore.getState().dock).toBe("bottom");
    expect(document.activeElement).toBe(trigger);

    // Szövegmezőben nem hat (macOS szókijelölés védelme)
    const input = document.createElement("input");
    container.appendChild(input);
    const ev = new KeyboardEvent("keydown", { key: "ArrowRight", altKey: true, shiftKey: true, bubbles: true });
    Object.defineProperty(ev, "target", { value: input });
    expect(dockFromAltShiftKey(ev)).toBeNull();
    expect(useInspectorDockStore.getState().dock).toBe("bottom");
  });
});

describe("Kézi méretezés: bal oldalon fordított irány, alul vízszintes elválasztó, RTL", () => {
  it("balra helyezve a fogantyú fordított irányba méretez (nyilak és pointer)", async () => {
    useInspectorDockStore.getState().setDock("start", true);
    await act(async () => root.render(renderShell()));
    const resizer = container.querySelector<HTMLDivElement>('[data-testid="inspector-resizer"]')!;
    expect(resizer.getAttribute("aria-orientation")).toBe("vertical");
    expect(resizer.getAttribute("data-edge")).toBe("start");

    // Bal oldali panelnél ArrowRight növel (+16), ArrowLeft csökkent (-16)
    await act(async () => {
      resizer.dispatchEvent(new KeyboardEvent("keydown", { key: "ArrowRight", bubbles: true }));
    });
    expect(useInspectorDockStore.getState().userW).toBe(INSPECTOR_W_DEFAULT + 16);

    await act(async () => {
      resizer.dispatchEvent(new KeyboardEvent("keydown", { key: "ArrowLeft", shiftKey: true, bubbles: true }));
    });
    expect(useInspectorDockStore.getState().userW).toBe(INSPECTOR_W_MIN);

    // Enter alapméretre állít
    await act(async () => {
      resizer.dispatchEvent(new KeyboardEvent("keydown", { key: "Enter", bubbles: true }));
    });
    expect(useInspectorDockStore.getState().userW).toBeNull();
    expect(localStorage.getItem(INSPECTOR_W_KEY)).toBeNull();
  });

  it("alul vízszintes elválasztó: ↑/↓ 16/64 px, Home/End, Enter és dupla kattintás", async () => {
    useInspectorDockStore.getState().setDock("bottom", true);
    await act(async () => root.render(renderShell()));
    const body = container.querySelector(".e2-body")!;
    vi.spyOn(body, "getBoundingClientRect").mockReturnValue({
      width: 1400,
      height: 760,
      top: 48,
      left: 0,
      right: 1400,
      bottom: 808,
      x: 0,
      y: 48,
      toJSON: () => ({}),
    });

    const resizer = container.querySelector<HTMLDivElement>('[data-testid="inspector-resizer"]')!;
    expect(resizer.getAttribute("aria-orientation")).toBe("horizontal");

    await act(async () => {
      resizer.dispatchEvent(new KeyboardEvent("keydown", { key: "ArrowUp", bubbles: true }));
    });
    expect(useInspectorDockStore.getState().userH).toBe(INSPECTOR_H_DEFAULT + 16);
    expect(localStorage.getItem(INSPECTOR_H_KEY)).toBe(String(INSPECTOR_H_DEFAULT + 16));

    await act(async () => {
      resizer.dispatchEvent(new KeyboardEvent("keydown", { key: "ArrowDown", shiftKey: true, bubbles: true }));
    });
    expect(useInspectorDockStore.getState().userH).toBe(INSPECTOR_H_DEFAULT + 16 - 64);

    await act(async () => {
      resizer.dispatchEvent(new KeyboardEvent("keydown", { key: "Home", bubbles: true }));
    });
    expect(useInspectorDockStore.getState().userH).toBe(INSPECTOR_H_MIN);

    await act(async () => {
      resizer.dispatchEvent(new KeyboardEvent("keydown", { key: "End", bubbles: true }));
    });
    expect(useInspectorDockStore.getState().userH).toBe(380); // 760 * 0.5

    await act(async () => {
      resizer.dispatchEvent(new KeyboardEvent("keydown", { key: "Enter", bubbles: true }));
    });
    expect(useInspectorDockStore.getState().userH).toBeNull();
    expect(localStorage.getItem(INSPECTOR_H_KEY)).toBeNull();

    // Dupla kattintás is törli a mentett magasságot
    await act(async () => useInspectorDockStore.getState().setUserH(320, true));
    await act(async () => {
      resizer.dispatchEvent(new MouseEvent("dblclick", { bubbles: true }));
    });
    expect(useInspectorDockStore.getState().userH).toBeNull();
    expect(localStorage.getItem(INSPECTOR_H_KEY)).toBeNull();
  });

  it("RTL-ben a Jobbra és Balra felirat a tényleges oldalt mondja és a megfelelő logikai értékre vált", async () => {
    document.documentElement.dir = "rtl";
    expect(visualSideToDock("right", true)).toBe("start");
    expect(visualSideToDock("left", true)).toBe("end");
    expect(dockToVisualSide("end", true)).toBe("left");
    expect(dockToVisualSide("start", true)).toBe("right");

    await act(async () => root.render(renderShell()));
    const trigger = container.querySelector<HTMLButtonElement>('[data-testid="btn-inspector-dock"]')!;
    await act(async () => trigger.click());

    // Alaphelyzet "end" -> RTL-ben vizuálisan balra, tehát a "Balra" menüpont van kipipálva
    const leftItem = document.querySelector<HTMLElement>('[data-testid="inspector-dock-left"]')!;
    const rightItem = document.querySelector<HTMLElement>('[data-testid="inspector-dock-right"]')!;
    expect(leftItem.getAttribute("aria-checked")).toBe("true");
    expect(rightItem.getAttribute("aria-checked")).toBe("false");

    // "Jobbra" választása RTL-ben "start"-ra állít, és „Oldalsáv: jobb oldalon” a bejelentés
    await act(async () => rightItem.click());
    expect(useInspectorDockStore.getState().dock).toBe("start");
    expect(container.querySelector('[data-testid="inspector-dock-live"]')?.textContent).toContain(
      "Oldalsáv: jobb oldalon"
    );
  });
});

describe("Beállítások › Általános váltó, animációmentesség és vászon-átméretezés", () => {
  it("a Beállítások „Oldalsáv helye” váltója szinkronban van a közös állapottal és mutatja a keskeny ablak megjegyzést", async () => {
    await act(async () => root.render(<GeneralTab readOnly={false} isRemote={false} />));
    expect(container.querySelector('[data-testid="settings-inspector-dock"]')).not.toBeNull();
    expect(
      container.querySelector('[data-testid="settings-inspector-dock-narrow-hint"]')?.textContent
    ).toContain("Keskeny ablakban fiókként nyílik");

    const bottomBtn = container.querySelector<HTMLButtonElement>('[data-testid="settings-inspector-dock-bottom"]')!;
    await act(async () => bottomBtn.click());
    expect(useInspectorDockStore.getState().dock).toBe("bottom");
    expect(localStorage.getItem(INSPECTOR_DOCK_KEY)).toBe("bottom");
    expect(document.documentElement.getAttribute("data-dock")).toBe("bottom");
  });

  it("alacsony grafikánál és csökkentett mozgásnál helyváltáskor nincs átmenet és nincs View Transitions", async () => {
    applyGfxToDocument("low");
    mockMatchMedia({ reducedMotion: true });
    const startVT = vi.fn();
    (document as unknown as { startViewTransition?: unknown }).startViewTransition = startVT;
    const animateSpy = vi.fn();
    (HTMLElement.prototype as unknown as { animate?: unknown }).animate = animateSpy;

    try {
      await act(async () => root.render(renderShell()));
      const trigger = container.querySelector<HTMLButtonElement>('[data-testid="btn-inspector-dock"]')!;
      await act(async () => trigger.click());
      const bottomItem = document.querySelector<HTMLElement>('[data-testid="inspector-dock-bottom"]')!;
      await act(async () => bottomItem.click());

      expect(startVT).not.toHaveBeenCalled();
      expect(animateSpy).not.toHaveBeenCalled();

      // A shell.css-ben a dokkolt .e2-inspector blokk nem tartalmaz transition-t
      const css = fs.readFileSync(
        path.resolve(process.cwd(), "src/shell/inspektor/shell.css"),
        "utf8"
      );
      const dockedBlock = css.match(/\.e2-inspector\s*\{[^}]*\}/)?.[0] ?? "";
      expect(dockedBlock).not.toContain("transition");
    } finally {
      delete (document as unknown as { startViewTransition?: unknown }).startViewTransition;
      delete (HTMLElement.prototype as unknown as { animate?: unknown }).animate;
    }
  });

  it("helyváltás után a színpad EQ-vászna követi az új méretet (ResizeObserver -> canvas.width/height)", async () => {
    const origGetCtx = HTMLCanvasElement.prototype.getContext;
    const origDpr = window.devicePixelRatio;
    const origRaf = window.requestAnimationFrame;
    const origCancelRaf = window.cancelAnimationFrame;
    let nextRafId = 1;
    const rafQueue = new Map<number, FrameRequestCallback>();
    const flushRaf = () => {
      const pending = Array.from(rafQueue.entries());
      rafQueue.clear();
      for (const [, cb] of pending) cb(0);
    };
    const fakeCtx = new Proxy(
      {
        createLinearGradient: () => ({ addColorStop() {} }),
        measureText: () => ({ width: 20 }),
      },
      {
        get(target, prop) {
          if (prop in target) return (target as Record<PropertyKey, unknown>)[prop];
          return () => {};
        },
      }
    );
    (HTMLCanvasElement.prototype as unknown as { getContext: () => unknown }).getContext = () => fakeCtx;
    Object.defineProperty(window, "devicePixelRatio", { value: 2, configurable: true, writable: true });
    window.requestAnimationFrame = ((cb: FrameRequestCallback) => {
      const id = nextRafId++;
      rafQueue.set(id, cb);
      return id;
    }) as typeof window.requestAnimationFrame;
    window.cancelAnimationFrame = ((id: number) => {
      rafQueue.delete(id);
    }) as typeof window.cancelAnimationFrame;

    try {
      const slots = buildSoundViewSlots();
      await act(async () => root.render(renderShell({ slots })));
      const canvas = container.querySelector<HTMLCanvasElement>('[data-testid="eq-spectrum-canvas"]')!;
      expect(canvas).not.toBeNull();

      let rectW = 900;
      let rectH = 500;
      vi.spyOn(canvas, "getBoundingClientRect").mockImplementation(() => ({
        width: rectW,
        height: rectH,
        top: 0,
        left: 0,
        right: rectW,
        bottom: rectH,
        x: 0,
        y: 0,
        toJSON: () => ({}),
      }));

      // Kezdeti (oldalsó) méret
      await act(async () => {
        triggerResize(canvas, rectW, rectH);
        flushRaf();
      });
      expect(canvas.width).toBe(1800);
      expect(canvas.height).toBe(1000);

      // Helyváltás alulra -> szélesebb, alacsonyabb színpad
      await act(async () => useInspectorDockStore.getState().setDock("bottom", true));
      rectW = 1360;
      rectH = 340;
      await act(async () => {
        triggerResize(canvas, rectW, rectH);
        flushRaf();
      });
      expect(canvas.width).toBe(2720);
      expect(canvas.height).toBe(680);
    } finally {
      (HTMLCanvasElement.prototype as unknown as { getContext: unknown }).getContext = origGetCtx;
      Object.defineProperty(window, "devicePixelRatio", { value: origDpr, configurable: true, writable: true });
      window.requestAnimationFrame = origRaf;
      window.cancelAnimationFrame = origCancelRaf;
    }
  });
});
