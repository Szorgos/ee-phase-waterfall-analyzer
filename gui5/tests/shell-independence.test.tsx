import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it } from "vitest";
import { DiagFpsBadge } from "@/components/DiagFpsBadge";
import { PlayerBar } from "@/components/PlayerBar";
import { TopRightControls } from "@/components/TopRightControls";
import { TestGridShell } from "@/shell/test-grid/Shell";
import type { ShellNavItem } from "@/shell/types";
import type { WorkspaceId } from "@/store/appStore";
import { buildLibraryViewSlots } from "@/views/LibraryView";
import { buildNowPlayingViewSlots } from "@/views/NowPlayingView";
import { buildSettingsViewSlots } from "@/views/SettingsView";
import { buildSoundViewSlots } from "@/views/SoundView";
import { buildToolsViewSlots } from "@/views/ToolsView";

// React 19 act() környezeti jelző jsdom-ban
(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

function slotsFor(view: WorkspaceId) {
  switch (view) {
    case "sound":
      return buildSoundViewSlots();
    case "library":
      return buildLibraryViewSlots();
    case "cover":
      return buildNowPlayingViewSlots();
    case "tools":
      return buildToolsViewSlots();
    case "settings":
      return buildSettingsViewSlots();
  }
}

const NAV_ITEMS: readonly ShellNavItem[] = [
  { id: "sound", label: "Hangzás", shortcut: "Alt+1", icon: null },
  { id: "library", label: "Zenetár", shortcut: "Alt+2", icon: null },
  { id: "cover", label: "Most szól", shortcut: "Alt+3", icon: null },
  { id: "tools", label: "Eszközök", shortcut: "Alt+4", icon: null },
  { id: "settings", label: "Beállítások", shortcut: "Alt+5", icon: null },
];

describe("Keretfüggetlenség: minden nézet renderelődik a shell/test-grid keretben (DESIGN.md 2.1)", () => {
  let container: HTMLDivElement;
  let root: Root;

  beforeAll(() => {
    // Közös szótár betöltése
    const i18nJsPath = path.resolve(process.cwd(), "../gui_i18n.js");
    const code = fs.readFileSync(i18nJsPath, "utf8");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(code, sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;

    // ResizeObserver & Canvas 2D minimális stub jsdom-hoz
    if (typeof globalThis.ResizeObserver === "undefined") {
      (globalThis as unknown as { ResizeObserver: unknown }).ResizeObserver = class {
        observe() {}
        unobserve() {}
        disconnect() {}
      };
    }
    if (!HTMLCanvasElement.prototype.getContext) {
      // eslint-disable-next-line @typescript-eslint/no-explicit-any
      (HTMLCanvasElement.prototype as any).getContext = () => null;
    }
  });

  beforeEach(() => {
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
  });

  afterEach(async () => {
    await act(async () => {
      root.unmount();
    });
    container.remove();
  });

  const views: ReadonlyArray<{ id: WorkspaceId; expectInspector: boolean; expectedTestId: string }> = [
    { id: "sound", expectInspector: true, expectedTestId: "eq-spectrum-canvas" },
    { id: "library", expectInspector: false, expectedTestId: "lib-subtab-albums" },
    { id: "cover", expectInspector: true, expectedTestId: "now-playing-stage" },
    { id: "tools", expectInspector: false, expectedTestId: "tools-workspace" },
    { id: "settings", expectInspector: false, expectedTestId: "settings-workspace" },
  ];

  for (const v of views) {
    it(`"${v.id}" munkaterület hibamentesen megjelenik a TestGridShell-ben`, async () => {
      await act(async () => {
        root.render(
          <TestGridShell
            navItems={NAV_ITEMS}
            activeView={v.id}
            onSelectView={() => {}}
            slots={slotsFor(v.id)}
            topRight={<TopRightControls />}
            playerBar={<PlayerBar />}
            inspectorOpen={false}
            onToggleInspector={() => {}}
            onCloseInspector={() => {}}
            inspectorToggleLabel="Inspektor"
            mainNavAriaLabel="Fő navigáció"
            closeLabel="Bezárás"
          />
        );
      });

      expect(container.querySelector('[data-shell="test-grid"]')).not.toBeNull();
      expect(container.querySelector('[data-slot="stage"]')).not.toBeNull();
      expect(container.querySelector('[data-slot="playerBar"]')).not.toBeNull();
      expect(Boolean(container.querySelector('[data-slot="inspector"]'))).toBe(v.expectInspector);
      expect(container.querySelector(`[data-testid="${v.expectedTestId}"]`)).not.toBeNull();
    });
  }

  it("F3: az Eszközök › Mérés oldal (eszköztár, színpad, inspektor) is megjelenik a TestGridShell-ben", async () => {
    await act(async () => {
      root.render(
        <TestGridShell
          navItems={NAV_ITEMS}
          activeView="tools"
          onSelectView={() => {}}
          slots={buildToolsViewSlots("measure")}
          topRight={<TopRightControls />}
          playerBar={<PlayerBar />}
          inspectorOpen={false}
          onToggleInspector={() => {}}
          onCloseInspector={() => {}}
          inspectorToggleLabel="Inspektor"
          mainNavAriaLabel="Fő navigáció"
          closeLabel="Bezárás"
        />
      );
    });
    expect(container.querySelector('[data-slot="inspector"]')).not.toBeNull();
    expect(container.querySelector('[data-testid="meas-toolbar"]')).not.toBeNull();
    // még nincs pont: a színpad az üres állapotot mutatja
    expect(container.querySelector('[data-testid="meas-empty"]')).not.toBeNull();
    expect(container.querySelector('[data-testid="meas-sec-points"]')).not.toBeNull();
  });

  it("DiagFpsBadge alapból kikapcsolva (nulla DOM), csak ?ui5fps=1 esetén jelenik meg", async () => {
    window.history.replaceState({}, "", "/gui5/index.html");
    await act(async () => {
      root.render(<DiagFpsBadge />);
    });
    expect(container.querySelector('[data-testid="diag-fps-badge"]')).toBeNull();

    window.history.replaceState({}, "", "/gui5/index.html?ui5fps=1");
    await act(async () => {
      root.render(<DiagFpsBadge />);
    });
    expect(container.querySelector('[data-testid="diag-fps-badge"]')).not.toBeNull();
    window.history.replaceState({}, "", "/gui5/index.html");
  });
});
