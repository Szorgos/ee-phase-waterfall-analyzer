/** K43: fájlból, kulcs nélkül megnyitott lapon a kapcsolati állapot a teendőt mondja, nem azt, hogy a motor áll. */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { GlobalBanners } from "@/components/GlobalBanners";
import { TopRightControls } from "@/components/TopRightControls";
import { useAppStore } from "@/store/appStore";

const state = vi.hoisted(() => ({ withoutKey: true }));
vi.mock("@/ws/localKey", async (original) => ({
  ...(await original<typeof import("@/ws/localKey")>()),
  openedWithoutKey: () => state.withoutKey,
}));

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const TEXT =
  "Ezt a lapot az Aqulify ablakából kell megnyitni. Ha a program most frissült, zárd be ezt az ablakot, és nyisd meg újra.";

describe("K43: kulcs nélkül megnyitott lap", () => {
  let container: HTMLDivElement;
  let root: Root;

  beforeAll(() => {
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8"), sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  });

  beforeEach(() => {
    vi.useFakeTimers();
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    useAppStore.setState({ connectionPhase: "disconnected", activeTargetId: "local", targets: [], lang: "hu", engineVersion: null });
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    vi.useRealTimers();
  });

  const show = () => {
    act(() => root.render(<><TopRightControls /><GlobalBanners /></>));
    act(() => {
      vi.advanceTimersByTime(1600);
    });
    return container.querySelector('[data-testid="banner-engine-offline"]');
  };

  it("a sáv és a jelvény a teendőt írja, újrapróbálás gomb nincs", () => {
    state.withoutKey = true;
    const banner = show();
    expect(banner?.textContent).toBe(TEXT);
    expect(container.querySelector('[data-testid="btn-engine-retry"]')).toBeNull();
    expect(container.innerHTML).toContain(TEXT);
    expect(container.innerHTML).not.toContain("Motor Offline");
  });

  it("kulccsal a megszokott szöveg marad", () => {
    state.withoutKey = false;
    const banner = show();
    expect(banner?.textContent).toContain("Motor Offline");
    expect(banner?.textContent).not.toContain(TEXT);
    expect(container.querySelector('[data-testid="btn-engine-retry"]')).not.toBeNull();
  });
});
