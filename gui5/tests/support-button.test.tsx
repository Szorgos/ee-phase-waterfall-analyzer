import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { SupportDialog } from "@/components/dialogs/SupportDialog";
import { TopRightControls } from "@/components/TopRightControls";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

describe("Támogatás gomb a felső sávban, klasszikus felület a „…” menüben", () => {
  let container: HTMLDivElement;
  let root: Root;

  beforeAll(() => {
    const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(code, sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  });

  beforeEach(() => {
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    // Motor nélkül is működnie kell mindkét gombnak
    useAppStore.setState({ connectionPhase: "disconnected", lang: "hu", targets: [] });
    useSystemStore.setState({ activeModal: null });
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    vi.restoreAllMocks();
  });

  const click = async (el: Element) => {
    await act(async () => {
      (el as HTMLElement).click();
    });
  };

  it("a Támogatás gomb menünyitás nélkül látszik, és megnyitja a párbeszédablakot", async () => {
    act(() => {
      root.render(
        <>
          <TopRightControls />
          <SupportDialog />
        </>
      );
    });
    const btn = container.querySelector('[data-testid="btn-open-support"]') as HTMLButtonElement;
    expect(btn).not.toBeNull();
    expect(btn.disabled).toBe(false);
    expect(btn.getAttribute("aria-label")).toBe("Támogatás");
    expect(btn.classList.contains("aq-support")).toBe(true);
    // A felirat keskeny ablakban a közös osztállyal rejtődik, a szív marad
    expect(btn.querySelector(".e2-classic-long")?.textContent).toBe("Támogatás");
    expect(document.querySelector('[data-testid="dialog-support"]')).toBeNull();

    await click(btn);

    expect(useSystemStore.getState().activeModal).toBe("support");
    expect(document.querySelector('[data-testid="dialog-support"]')).not.toBeNull();
  });

  it("a régi felületre váltás a „…” menüből érhető el, és a váltást hívja", async () => {
    const spy = vi.spyOn(wsSession, "switchToClassicUi").mockImplementation(() => {});
    act(() => {
      root.render(<TopRightControls />);
    });
    expect(document.querySelector('[data-testid="btn-back-to-classic"]')).toBeNull();

    await click(container.querySelector('[data-testid="btn-top-more"]')!);
    const item = document.querySelector('[data-testid="btn-back-to-classic"]')!;
    expect(item).not.toBeNull();
    expect(item.getAttribute("role")).toBe("menuitem");
    expect(item.textContent).toContain("Vissza a régi felületre");

    await click(item);
    expect(spy).toHaveBeenCalledTimes(1);
  });
});
