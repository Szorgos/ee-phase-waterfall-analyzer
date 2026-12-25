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

describe("Támogatás a felső sáv „…” menüjében (K2, A terv); a menüben nincs régi felület", () => {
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

  it("a Támogatás a „…” menü pontja: motor nélkül is él, mindig feliratos, és megnyitja a párbeszédablakot", async () => {
    act(() => {
      root.render(
        <>
          <TopRightControls />
          <SupportDialog />
        </>
      );
    });
    // a menüpont csak a nyitott menüben van
    expect(container.querySelector('[data-testid="btn-open-support"]')).toBeNull();
    await click(container.querySelector('[data-testid="btn-top-more"]')!);
    const menu = document.querySelector('[data-testid="top-more-menu"]')!;
    const btn = menu.querySelector('[data-testid="btn-open-support"]') as HTMLElement;
    expect(btn).not.toBeNull();
    // motor nélkül a Távirányító és a Hibajelentés tiltott, a Támogatás nem
    expect(btn.hasAttribute("data-disabled")).toBe(false);
    expect(btn.getAttribute("aria-disabled")).not.toBe("true");
    expect(menu.querySelector('[data-testid="btn-open-remote"]')!.getAttribute("aria-disabled")).toBe("true");
    expect(btn.classList.contains("aq-support")).toBe(true);
    // A felirat a menüben mindig látszik (nincs rajta a keskeny ablakban rejtő osztály); a rózsaszín példány csak dísz
    const labels = [...btn.querySelectorAll(".aq-support-label")];
    expect(labels.map((l) => l.textContent)).toEqual(["Támogatás", "Támogatás"]);
    expect(btn.querySelector(".e2-classic-long")).toBeNull();
    expect(btn.querySelector(".aq-support-pink")!.getAttribute("aria-hidden")).toBe("true");
    expect(btn.querySelector(".aq-support-base")!.hasAttribute("aria-hidden")).toBe(false);
    expect(document.querySelector('[data-testid="dialog-support"]')).toBeNull();

    await click(btn);

    expect(useSystemStore.getState().activeModal).toBe("support");
    expect(document.querySelector('[data-testid="dialog-support"]')).not.toBeNull();
  });

  it("A8: a sávban is ott van a szív és a rövid felirat; motor nélkül is él, és ugyanazt az ablakot nyitja", async () => {
    act(() => {
      root.render(
        <>
          <TopRightControls />
          <SupportDialog />
        </>
      );
    });
    const btn = container.querySelector('[data-testid="btn-top-support"]') as HTMLButtonElement;
    expect(btn.disabled).toBe(false);
    expect(btn.getAttribute("aria-label")).toBe("Támogatás");
    expect(btn.getAttribute("title")).toContain("Az Aqulify ingyenes");
    expect(btn.querySelector(".aq-support-base svg")).not.toBeNull();
    expect(btn.querySelector(".aq-support-base .aq-support-label")!.textContent).toBe("Támogatás");
    await click(btn);
    expect(useSystemStore.getState().activeModal).toBe("support");
    expect(document.querySelector('[data-testid="dialog-support"]')).not.toBeNull();

    // keskeny fokozatokban csak a szív marad
    const css = fs.readFileSync(path.resolve(process.cwd(), "src/shell/inspektor/shell.css"), "utf8");
    for (const tier of [1, 2, 3, 4, 5]) {
      expect(css).toMatch(new RegExp(`\\[data-topbar-tier="${tier}"\\] \\.e2-top-support \\.aq-support-label[^}]*display: none`));
    }
  });

  it("C lépés (2026-12-21): nyugalomban nincs animáció, csak rámutatáskor/fókusznál mozdul; csökkentett mozgásnál akkor sem", async () => {
    const css = fs.readFileSync(path.resolve(process.cwd(), "src/styles/support.css"), "utf8").replace(/\/\*[\s\S]*?\*\//g, "");
    // végtelen (vagy bármilyen kulcskockás) animáció nincs a fájlban
    expect(css).not.toMatch(/infinite/);
    expect(css).not.toMatch(/@keyframes/);
    expect(css).not.toMatch(/animation\s*:/);
    // a mozdulás csak :hover / :focus-visible szabályban van
    const rules = [...css.matchAll(/([^{}@]+)\{([^{}]*)\}/g)].map((m) => ({ sel: m[1]!.trim(), body: m[2]! }));
    const moving = rules.filter((r) => /transform\s*:\s*scale/.test(r.body));
    expect(moving.length).toBeGreaterThan(0);
    for (const r of moving) for (const s of r.sel.split(",")) expect(s).toMatch(/:hover|:focus-visible/);
    // csökkentett mozgásnál a rámutatás sem nagyít, és átmenet sincs
    const rm = /@media \(prefers-reduced-motion: reduce\)\s*\{([\s\S]*?)\n\}/.exec(css)?.[1] ?? "";
    expect(rm).toMatch(/\.aq-support:hover,\s*\.aq-support:focus-visible\s*\{\s*transform:\s*none;/);
    expect(rm).toMatch(/transition:\s*none/);

    // a valódi gomb nyugalmi számított stílusa: nincs animáció és nincs nagyítás
    const style = document.createElement("style");
    style.textContent = css;
    document.head.appendChild(style);
    try {
      // Élő motorral a menü első pontja (Távirányító) kapja a fókuszt, így a Támogatás nyugalomban van. (Motor nélkül
      // az első két pont tiltott, a megnyitott menü fókusza a Támogatásra kerül: az a fókuszos állapot, nem a nyugalmi.)
      act(() => useAppStore.setState({ connectionPhase: "connected" }));
      act(() => {
        root.render(<TopRightControls />);
      });
      await click(container.querySelector('[data-testid="btn-top-more"]')!);
      const btn = document.querySelector('[data-testid="btn-open-support"]') as HTMLElement;
      expect(btn).not.toBeNull();
      expect(document.activeElement).not.toBe(btn);
      expect(btn.querySelectorAll(".aq-support-face")).toHaveLength(2);
      const cs = getComputedStyle(btn);
      expect(cs.animationName === "" || cs.animationName === "none").toBe(true);
      expect(cs.transform === "" || cs.transform === "none").toBe(true);
      for (const face of btn.querySelectorAll(".aq-support-face")) {
        const fs2 = getComputedStyle(face);
        expect(fs2.animationName === "" || fs2.animationName === "none").toBe(true);
      }
    } finally {
      style.remove();
    }
  });

  it("a „…” menüben nincs visszaút a megszűnt régi felületre", async () => {
    act(() => {
      root.render(<TopRightControls />);
    });
    await click(container.querySelector('[data-testid="btn-top-more"]')!);
    const menu = document.querySelector('[data-testid="top-more-menu"]');
    expect(menu).not.toBeNull();
    expect(document.querySelector('[data-testid="btn-back-to-classic"]')).toBeNull();
    expect(menu!.textContent).not.toContain("régi felület");
    expect("switchToClassicUi" in wsSession).toBe(false);
  });
});
