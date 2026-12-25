// @vitest-environment jsdom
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
import { useDspStore } from "@/store/dspStore";
import { buildLibraryViewSlots } from "@/views/LibraryView";
import { buildSettingsViewSlots } from "@/views/SettingsView";
import { buildSoundViewSlots } from "@/views/SoundView";
import { AnalogStage } from "@/views/sound/AnalogStage";
import * as wsSession from "@/ws/session";

/**
 * Eszközsorok telefonméretben (2026-12-21): 375–414 px-en a Hang nézet színpadváltója, a Zenetár alnézet-fülei és
 * a Beállítások alfülsora ikonnal és felirattal szélesebb volt a képernyőnél (levágott gomb, oldalra gördülés);
 * az Analóg gépválasztó ugyanígy. A jsdom nem számol elrendezést, ezért a szélességet az élő próba mérte
 * (jelentes-eszkozsor-telefon-2026-12-21.md); itt a valódi nézeteket rendereljük, és azt ellenőrizzük, hogy a
 * telefonos osztály a helyén van, a felirat megmarad (sr-only + title), és a CSS-szabály megvan.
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
  if (!HTMLCanvasElement.prototype.getContext) {
    (HTMLCanvasElement.prototype as unknown as { getContext: () => null }).getContext = () => null;
  }
});

beforeEach(() => {
  localStorage.clear();
  useAppStore.setState({ lang: "hu" });
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(async () => {
  await act(async () => root.unmount());
  container.remove();
  vi.restoreAllMocks();
});

async function renderView(view: WorkspaceId) {
  const slots =
    view === "sound" ? buildSoundViewSlots() : view === "library" ? buildLibraryViewSlots() : buildSettingsViewSlots();
  await act(async () =>
    root.render(
      <InspektorShell
        navItems={NAV}
        activeView={view}
        onSelectView={() => {}}
        slots={slots}
        topRight={<TopRightControls />}
        playerBar={null}
        inspectorOpen={false}
        onToggleInspector={() => {}}
        onCloseInspector={() => {}}
        inspectorToggleLabel="Inspektor"
        mainNavAriaLabel="Fő navigáció"
        closeLabel="Bezárás"
      />
    )
  );
}

/** A telefonos ikonos váltó szerződése: minden gombban ikon és felirat, a title a felirat szövege. */
function expectIconsPhone(group: Element | null, expectedButtons: number) {
  expect(group, "a váltó megvan").not.toBeNull();
  expect(group!.classList.contains("aq-seg"), "aq-seg").toBe(true);
  expect(group!.classList.contains("aq-seg-phone-icons"), "telefonos ikonos osztály").toBe(true);
  const buttons = [...group!.querySelectorAll(":scope > button")];
  expect(buttons).toHaveLength(expectedButtons);
  for (const b of buttons) {
    const label = b.querySelector(":scope > span")?.textContent?.trim() ?? "";
    expect(b.querySelector(":scope > svg"), `ikon: ${label}`).not.toBeNull();
    expect(label.length, "a felirat a DOM-ban marad (sr-only)").toBeGreaterThan(0);
    expect(b.getAttribute("title"), `title: ${label}`).toBe(label);
  }
}

describe("Eszközsorok telefonméretben: a valódi nézetek", () => {
  it("Hang nézet: a Görbe / 3D vízesés / Analóg váltó telefonon ikonos, a feliratok megmaradnak", async () => {
    await renderView("sound");
    const analogBtn = container.querySelector('[data-testid="btn-stage-analog"]');
    expectIconsPhone(analogBtn?.parentElement ?? null, 4);
    expect(analogBtn!.getAttribute("title")).toBe("Analóg");
  });

  it("Zenetár: az 5 alnézet-fül telefonon ikonos, a feliratok megmaradnak", async () => {
    await renderView("library");
    const group = container.querySelector('[data-testid="lib-subtab-radio"]')?.parentElement ?? null;
    expectIconsPhone(group, 5);
    expect(group!.getAttribute("role")).toBe("tablist");
  });

  it("Beállítások: az 5 csoport ikon nélküli lista, telefonon tördelhető, a feliratok megmaradnak", async () => {
    await renderView("settings");
    const group = container.querySelector('[data-testid="settings-tablist"]');
    expect(group, "a csoportlista megvan").not.toBeNull();
    expect(group!.classList.contains("aq-set-nav")).toBe(true);
    expect(group!.getAttribute("role")).toBe("tablist");
    const buttons = [...group!.querySelectorAll(":scope > button")];
    expect(buttons).toHaveLength(5);
    for (const b of buttons) {
      // a név látható szöveg (nem ikon mögé rejtett felirat), alatta az állapotsor
      expect(b.querySelector(":scope > span")!.textContent!.trim().length).toBeGreaterThan(0);
      expect(b.querySelector(":scope > small"), "állapotsor").not.toBeNull();
      expect(b.querySelector(":scope > svg"), "ikon nincs").toBeNull();
    }
    // ikon nélküli listán az ikonos osztály a feliratot is elrejtené
    expect(group!.classList.contains("aq-seg-phone-icons")).toBe(false);
  });

  it("Analóg színpad: a gépválasztó telefonon tördelhető (ikon nélküli váltó)", async () => {
    vi.spyOn(wsSession, "subscribeSpectrum").mockImplementation(() => () => {});
    vi.spyOn(wsSession, "sendEngineMessage").mockReturnValue(true);
    useDspStore.setState({ stageMode: "analog", analogMachine: "reel" });
    await act(async () => root.render(<AnalogStage />));
    const group = container.querySelector('[data-testid="btn-analog-machine-led"]')?.parentElement ?? null;
    expect(group).not.toBeNull();
    expect(group!.classList.contains("aq-seg-phone-wrap")).toBe(true);
    // a telefonos 2×2-es rács négy gépre készült
    expect(group!.querySelectorAll(":scope > button")).toHaveLength(4);
    // ikon nélküli váltón az ikonos osztály a feliratot is elrejtené
    expect(group!.classList.contains("aq-seg-phone-icons")).toBe(false);
  });
});

describe("Eszközsorok telefonméretben: CSS-szerződés", () => {
  const appCss = fs.readFileSync(path.resolve(process.cwd(), "src/styles/app.css"), "utf8");
  const phoneBlock = /@media \(max-width: 640px\) \{\s*:root \.aq-seg\.aq-seg-phone-icons[\s\S]*?\n\}/.exec(appCss)?.[0] ?? "";

  it("640 px alatt az ikonos váltó felirata sr-only (nem display:none), a tördelhető váltó összenyomható", () => {
    expect(phoneBlock.length, "a telefonos blokk megvan").toBeGreaterThan(0);
    expect(phoneBlock).toMatch(/\.aq-seg-phone-icons > button > span\s*\{[^}]*clip-path:\s*inset\(50%\)/);
    expect(phoneBlock).not.toMatch(/\.aq-seg-phone-icons[^{]*\{[^}]*display:\s*none/);
    expect(phoneBlock).toMatch(/\.aq-seg-phone-wrap\s*\{[^}]*grid-template-columns:\s*repeat\(2,\s*minmax\(0,\s*1fr\)\)/);
    // szó közbeni törés nincs (csak végső esetben, a gombon belül)
    expect(phoneBlock).not.toMatch(/\.aq-seg-phone-wrap[^{]*\{[^}]*overflow-wrap:\s*anywhere/);
    expect(phoneBlock).toMatch(/\.aq-seg-phone-wrap > button\s*\{[^}]*white-space:\s*normal/);
  });

  it("keskeny színpadon a Beállítások csoportjai sorba törnek: nincs oldalra gördülés, a név nem tűnik el", () => {
    const css = fs.readFileSync(path.resolve(process.cwd(), "src/styles/views/settings.css"), "utf8");
    const narrow = /@container \(max-width: 760px\) \{[\s\S]*?\n\}/.exec(css)?.[0] ?? "";
    expect(narrow.length, "a keskeny blokk megvan").toBeGreaterThan(0);
    expect(narrow).toMatch(/\.aq-set-nav\s*\{[^}]*flex-wrap:\s*wrap/);
    expect(narrow).not.toMatch(/overflow-x:\s*(auto|scroll)/);
    // csak az állapotsor és a lábléc marad el, a csoport neve nem
    expect(narrow).not.toMatch(/\.aq-set-nav > button > span[^{]*\{[^}]*display:\s*none/);
    expect(narrow).not.toMatch(/\.aq-set-nav > button\s*\{[^}]*display:\s*none/);
  });

  it("a gyökéren nincs vízszintes overflow-tiltás (nem takarjuk el a tünetet)", () => {
    const shellCss = fs.readFileSync(path.resolve(process.cwd(), "src/shell/inspektor/shell.css"), "utf8");
    for (const css of [appCss, shellCss]) {
      expect(css).not.toMatch(/(?:html|body|:root)\s*\{[^}]*overflow-x:\s*hidden/);
    }
  });
});
