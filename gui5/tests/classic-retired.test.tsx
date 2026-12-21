import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { GlobalBanners } from "@/components/GlobalBanners";
import { useAppStore } from "@/store/appStore";
import { resetClassicUiRetiredNoticeForTest, takeClassicUiRetiredNotice } from "@/utils/classicUiRetired";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

/**
 * A régi (4.x) felület megszűnt (L1, 2026-12-21):
 * - aki eddig azt választotta (`aqulify_ui_version` = "4"), egyszer tájékoztató sávot kap, és a kulcs törlődik;
 * - a gui5 indulási őre hiba esetén nem irányít át sehova, hanem statikus hibaüzenetet mutat;
 * - a régi HTML (amíg a csomagban van) mindig az 5.0-ra irányít át, és nem írja vissza a „4”-et.
 */

const KEY = "aqulify_ui_version";

describe("Egyszeri tájékoztató a régi felület megszűnéséről", () => {
  let container: HTMLDivElement;
  let root: Root;

  beforeAll(() => {
    const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(code, sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  });

  beforeEach(() => {
    localStorage.clear();
    resetClassicUiRetiredNoticeForTest();
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    useAppStore.setState({ connectionPhase: "connected", lang: "hu", activeTargetId: "local", targets: [] });
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
  });

  it("„4” mellett egyszer megjelenik, bezárható, és a kulcs törlődik", () => {
    localStorage.setItem(KEY, "4");
    act(() => root.render(<GlobalBanners />));
    const banner = document.querySelector('[data-testid="banner-classic-retired"]');
    expect(banner).not.toBeNull();
    expect(banner!.textContent).toContain("A régi felület megszűnt");
    expect(localStorage.getItem(KEY)).toBeNull();

    act(() => (document.querySelector('[data-testid="btn-classic-retired-dismiss"]') as HTMLButtonElement).click());
    expect(document.querySelector('[data-testid="banner-classic-retired"]')).toBeNull();

    // Következő indulás (új munkamenet): a kulcs már nincs, a sáv nem jön vissza
    resetClassicUiRetiredNoticeForTest();
    expect(takeClassicUiRetiredNotice()).toBe(false);
  });

  it("„5” vagy hiányzó kulcs mellett nincs sáv; az „5” is törlődik", () => {
    localStorage.setItem(KEY, "5");
    act(() => root.render(<GlobalBanners />));
    expect(document.querySelector('[data-testid="banner-classic-retired"]')).toBeNull();
    expect(localStorage.getItem(KEY)).toBeNull();
  });
});

describe("Indulási őr (gui5/index.html): nincs visszaesés a régi felületre", () => {
  const indexHtml = fs.readFileSync(path.resolve(process.cwd(), "index.html"), "utf8");
  const guard = /<script>([\s\S]*?)<\/script>/.exec(indexHtml)![1]!;

  afterEach(() => {
    vi.useRealTimers();
    document.getElementById("aqStartFail")?.remove();
    delete (window as { __aqMarkUi5Mounted?: unknown }).__aqMarkUi5Mounted;
    window.__aqUi5Mounted = false;
  });

  it("a forrásban nincs hivatkozás a régi felületre", () => {
    expect(indexHtml).not.toContain("gui_integrated_system");
    expect(indexHtml).not.toContain("ui5fail");
    expect(indexHtml).not.toContain("aqulify_ui_version");
  });

  it("8 s után felcsatolás nélkül hibaüzenet jelenik meg, átirányítás nélkül; Újratöltés gombbal", () => {
    vi.useFakeTimers();
    const hrefBefore = window.location.href;
    document.documentElement.setAttribute("lang", "hu");
    new Function(guard)();
    expect(document.getElementById("aqStartFail")).toBeNull();
    vi.advanceTimersByTime(8000);
    const box = document.querySelector('[data-testid="start-failure"]');
    expect(box).not.toBeNull();
    expect(box!.getAttribute("role")).toBe("alert");
    expect(box!.querySelector('[data-testid="btn-start-failure-reload"]')).not.toBeNull();
    expect(window.location.href).toBe(hrefBefore);
  });

  it("csatolás előtti hiba után megjelenik, a késői felcsatolás eltünteti", () => {
    vi.useFakeTimers();
    new Function(guard)();
    window.dispatchEvent(new ErrorEvent("error", { message: "teszthiba" }));
    expect(document.getElementById("aqStartFail")).not.toBeNull();
    window.__aqMarkUi5Mounted?.();
    expect(document.getElementById("aqStartFail")).toBeNull();
    vi.advanceTimersByTime(9000);
    expect(document.getElementById("aqStartFail")).toBeNull();
  });
});

describe("A régi HTML már csak átirányít", () => {
  it("a fejléc-szkript nem írja vissza a „4”-et, és a ui/ui5fail nélkül irányít a gui5-re", () => {
    const html = fs.readFileSync(path.resolve(process.cwd(), "../gui_integrated_system.html"), "utf8");
    const head = /<script>([\s\S]*?)<\/script>/.exec(html)![1]!;
    expect(head).not.toContain("setItem");
    const replaced: string[] = [];
    const fakeWindow = {
      location: {
        search: "?ui=4&ui5fail=1&ws_port=47896",
        replace: (u: string) => replaced.push(u),
      },
    };
    vm.runInNewContext(head, { window: fakeWindow, URLSearchParams });
    expect(replaced).toEqual(["./gui5/index.html?ws_port=47896"]);
  });
});
