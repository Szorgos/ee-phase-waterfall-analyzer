import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { TopRightControls } from "@/components/TopRightControls";
import { InspektorShell } from "@/shell/inspektor/Shell";
import type { ShellNavItem } from "@/shell/types";
import { useAppStore, type WorkspaceId } from "@/store/appStore";
import { switchThemeWithTransition } from "@/theme/themes";
import { GeneralTab } from "@/views/settings/GeneralTab";

/**
 * 1. lépés: témaváltó (azonnal vált View Transitions nélkül, sötét → világos → rendszer), pirula-fülsor a keretben,
 * Grafika kapcsoló a Beállításokban (a felirat a tényleges állapotot mondja).
 */

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const NAV: readonly ShellNavItem[] = [
  { id: "sound", label: "Hangzás", shortcut: "Alt+1", icon: null },
  { id: "library", label: "Zenetár", shortcut: "Alt+2", icon: null },
  { id: "cover", label: "Most szól", shortcut: "Alt+3", icon: null },
  { id: "tools", label: "Eszközök", shortcut: "Alt+4", icon: null },
  { id: "settings", label: "Beállítások", shortcut: "Alt+5", icon: null },
];

let container: HTMLDivElement;
let root: Root;

beforeAll(() => {
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  if (typeof globalThis.ResizeObserver === "undefined") {
    (globalThis as unknown as { ResizeObserver: unknown }).ResizeObserver = class {
      observe() {}
      unobserve() {}
      disconnect() {}
    };
  }
});

beforeEach(() => {
  localStorage.clear();
  useAppStore.setState({ lang: "hu" });
  document.documentElement.setAttribute("data-gfx", "full");
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(async () => {
  await act(async () => root.unmount());
  container.remove();
});

const q = (id: string) => container.querySelector<HTMLElement>(`[data-testid="${id}"]`);

describe("Témaváltó a felső sávban", () => {
  it("View Transitions nélkül azonnal vált: sötét → világos → rendszer → sötét, a családon belül", async () => {
    expect("startViewTransition" in document).toBe(false);
    await act(async () => useAppStore.getState().setThemePref("laguna-dark"));
    await act(async () => root.render(<TopRightControls />));
    const btn = q("btn-theme-toggle")!;
    expect(btn.getAttribute("data-state")).toBe("dark");
    expect(btn.getAttribute("aria-label")).toContain("Világos");

    await act(async () => btn.click());
    expect(useAppStore.getState().themePref).toBe("laguna-light");
    expect(document.documentElement.getAttribute("data-theme")).toBe("laguna-light");
    expect(q("btn-theme-toggle")!.getAttribute("data-state")).toBe("light");

    await act(async () => q("btn-theme-toggle")!.click());
    expect(useAppStore.getState().themePref).toBe("system");
    expect(q("btn-theme-toggle")!.getAttribute("data-state")).toBe("system");
    // „Rendszer a családon belül”: a Lagúna marad (jsdom-ban nincs világos rendszerpreferencia → sötét)
    expect(document.documentElement.getAttribute("data-theme")).toBe("laguna-dark");
    expect(localStorage.getItem("aqulify_theme")).toBe("system");
    expect(localStorage.getItem("aqulify_theme_family")).toBe("laguna");

    await act(async () => q("btn-theme-toggle")!.click());
    expect(useAppStore.getState().themePref).toBe("laguna-dark");
    expect(document.documentElement.getAttribute("data-theme")).toBe("laguna-dark");
  });

  it("switchThemeWithTransition: tartalékon az apply azonnal lefut, és nem indul áttűnés", () => {
    const apply = vi.fn();
    expect(switchThemeWithTransition(apply, null)).toBe(false);
    expect(apply).toHaveBeenCalledTimes(1);
  });

  it("View Transitions mellett az apply az áttűnésen belül fut (kör alakú áttűnés)", () => {
    const apply = vi.fn();
    const start = vi.fn((cb: () => void) => {
      cb();
      return { ready: Promise.resolve() };
    });
    (document as unknown as { startViewTransition?: unknown }).startViewTransition = start;
    document.documentElement.animate = vi.fn() as unknown as typeof document.documentElement.animate;
    try {
      expect(switchThemeWithTransition(apply, null)).toBe(true);
      expect(start).toHaveBeenCalledTimes(1);
      expect(apply).toHaveBeenCalledTimes(1);
    } finally {
      delete (document as unknown as { startViewTransition?: unknown }).startViewTransition;
    }
  });

  it("a felső sáv nyelvválasztója ugyanazt a nyelvváltást hívja, mint a Beállítások", async () => {
    await act(async () => root.render(<TopRightControls />));
    const sel = q("top-lang-select") as HTMLSelectElement;
    expect(sel.value).toBe("hu");
    await act(async () => {
      sel.value = "en";
      sel.dispatchEvent(new Event("change", { bubbles: true }));
    });
    expect(useAppStore.getState().lang).toBe("en");
    await act(async () => useAppStore.setState({ lang: "hu" }));
  });
});

describe("Pirula-fülsor a keretben", () => {
  function renderShell(view: WorkspaceId, stage: React.ReactNode = <div />) {
    return root.render(
      <InspektorShell
        navItems={NAV}
        activeView={view}
        onSelectView={() => {}}
        slots={{ stage }}
        topRight={null}
        playerBar={null}
        inspectorOpen={false}
        onToggleInspector={() => {}}
        onCloseInspector={() => {}}
        inspectorToggleLabel="Inspektor"
        mainNavAriaLabel="Fő navigáció"
        closeLabel="Bezárás"
      />,
    );
  }

  it("minden fül tab-{id} testid-et kap, a pirula a kijelölt fül sorszámán áll", async () => {
    await act(async () => renderShell("cover"));
    for (const it of NAV) expect(q(`tab-${it.id}`)).not.toBeNull();
    expect(q("tab-cover")!.getAttribute("aria-selected")).toBe("true");
    expect(q("tab-sound")!.getAttribute("aria-selected")).toBe("false");
    const nav = container.querySelector<HTMLElement>('[role="tablist"]')!;
    expect(nav.style.getPropertyValue("--tab-i")).toBe("2");
    expect(nav.style.getPropertyValue("--tab-n")).toBe("5");
    expect(container.querySelectorAll(".aq-pill")).toHaveLength(1);
    expect(q("shell-atmosphere")).not.toBeNull();
  });

  it("nézetváltáskor lépcsős belépés indul a színpad kártyáin, az első megjelenéskor nem", async () => {
    const animate = vi.fn();
    (HTMLElement.prototype as unknown as { animate: unknown }).animate = animate;
    const origUA = navigator.userAgent;
    Object.defineProperty(navigator, "userAgent", {
      value: "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0",
      configurable: true,
    });
    try {
      const cards = (
        <>
          <section className="aq-card" />
          <section className="aq-card" />
        </>
      );
      await act(async () => renderShell("sound", cards));
      expect(animate).not.toHaveBeenCalled();
      await act(async () => renderShell("library", cards));
      expect(animate).toHaveBeenCalledTimes(2);
    } finally {
      Object.defineProperty(navigator, "userAgent", { value: origUA, configurable: true });
      delete (HTMLElement.prototype as unknown as { animate?: unknown }).animate;
    }
  });
});

describe("Grafika kapcsoló (Beállítások → Általános → Megjelenés)", () => {
  it("Alacsony grafikára vált, menti, és a felirat a tényleges állapotot mondja", async () => {
    useAppStore.setState({ gfxMode: "full", gfxSource: "default" });
    await act(async () => root.render(<GeneralTab readOnly={false} isRemote={false} />));
    expect(q("settings-gfx-full")!.getAttribute("aria-pressed")).toBe("true");
    expect(q("settings-gfx-now")!.textContent).toBe("Most: Teljes");

    await act(async () => q("settings-gfx-low")!.click());
    expect(document.documentElement.getAttribute("data-gfx")).toBe("low");
    expect(localStorage.getItem("aqulify_gfx")).toBe("low");
    expect(q("settings-gfx-low")!.getAttribute("aria-pressed")).toBe("true");
    expect(q("settings-gfx-now")!.textContent).toBe("Most: Alacsony grafika");
  });

  it("ha a telepítő állította be, és a felhasználó nem választott, ezt írja ki", async () => {
    useAppStore.setState({ gfxMode: "low", gfxSource: "installer" });
    await act(async () => root.render(<GeneralTab readOnly={false} isRemote={false} />));
    expect(q("settings-gfx-now")!.textContent).toBe(
      "Most: Alacsony grafika (a telepítő állította be ezen a gépen)",
    );
  });
});
