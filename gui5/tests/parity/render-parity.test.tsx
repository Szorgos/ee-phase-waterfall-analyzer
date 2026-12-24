import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it } from "vitest";
import { GlobalBanners } from "@/components/GlobalBanners";
import { PlayerBar } from "@/components/PlayerBar";
import { TopRightControls } from "@/components/TopRightControls";
import { InspektorShell } from "@/shell/inspektor/Shell";
import { useInspectorDockStore, type InspectorDock } from "@/shell/inspektor/useInspectorDock";
import type { ShellNavItem } from "@/shell/types";
import type { WorkspaceId } from "@/store/appStore";
import { buildLibraryViewSlots } from "@/views/LibraryView";
import { buildNowPlayingViewSlots } from "@/views/NowPlayingView";
import { buildSettingsViewSlots } from "@/views/SettingsView";
import { buildSoundViewSlots } from "@/views/SoundView";
import { buildToolsViewSlots } from "@/views/ToolsView";

/**
 * Megjelenítési paritás a V3 keretben (terv 5. pont): az 5.1.2 nézetei az új Inspektor-keretben (pirula-fülsor,
 * atmoszféra, kártya-inspektor) is megjelennek, és a keret élő tesztekben használt elemei a helyükön vannak.
 * A statikus testid-lista egymagában nem bizonyít megjelenést, ezért itt ténylegesen renderelünk.
 */

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const NAV: readonly ShellNavItem[] = [
  { id: "sound", label: "Hangzás", shortcut: "Alt+1", icon: null },
  { id: "library", label: "Zenetár", shortcut: "Alt+2", icon: null },
  { id: "cover", label: "Most szól", shortcut: "Alt+3", icon: null },
  { id: "tools", label: "Eszközök", shortcut: "Alt+4", icon: null },
  { id: "settings", label: "Beállítások", shortcut: "Alt+5", icon: null },
];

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
  useInspectorDockStore.getState().reloadFromStorage();
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(async () => {
  await act(async () => root.unmount());
  container.remove();
});

const views: ReadonlyArray<{ id: WorkspaceId; inspector: boolean; testIds: string[] }> = [
  // csak az állapottól független elemek (a hangerő, a Hangminőség-kártya és az EQ-inspektor a motor állapotától függ)
  { id: "sound", inspector: true, testIds: ["eq-spectrum-canvas"] },
  { id: "library", inspector: false, testIds: ["lib-subtab-albums"] },
  { id: "cover", inspector: true, testIds: ["now-playing-stage"] },
  { id: "tools", inspector: false, testIds: ["tools-workspace", "tool-card-autoeq", "tool-card-room"] },
  { id: "settings", inspector: false, testIds: ["settings-workspace", "settings-subtab-output", "settings-subtab-rate"] },
];

describe("Megjelenítési paritás az új Inspektor-keretben", () => {
  const docks: readonly InspectorDock[] = ["end", "start", "bottom"];
  for (const dock of docks) {
    for (const v of views) {
      it(`"${v.id}" (dock=${dock}): a nézet, a fülsor, a felső sáv és a lejátszósáv elemei megjelennek`, async () => {
        useInspectorDockStore.getState().setDock(dock, true);
        await act(async () =>
          root.render(
            <InspektorShell
              navItems={NAV}
              activeView={v.id}
              onSelectView={() => {}}
              slots={slotsFor(v.id)}
              topRight={<TopRightControls />}
              banners={<GlobalBanners />}
              playerBar={<PlayerBar />}
              inspectorOpen={false}
              onToggleInspector={() => {}}
              onCloseInspector={() => {}}
              inspectorToggleLabel="Inspektor"
              mainNavAriaLabel="Fő navigáció"
              closeLabel="Bezárás"
              inspectorResizeLabel="Inspektor szélessége"
              inspectorResizeHeightLabel="Inspektor magassága"
            />,
          ),
        );
        const has = (id: string) => container.querySelector(`[data-testid="${id}"]`) !== null;
        for (const id of v.testIds) expect(has(id), id).toBe(true);
        // keret: pirula-fülsor, atmoszféra, felső sáv (témaváltó, nyelv, motorjelvény), lejátszósáv
        for (const n of NAV) expect(has(`tab-${n.id}`), `tab-${n.id}`).toBe(true);
        expect(container.querySelector(`#tab-${v.id}`)?.getAttribute("aria-selected")).toBe("true");
        for (const id of [
          "shell-atmosphere",
          "btn-theme-toggle",
          "top-lang-select",
          // a motorjelvény állapotszövege mindig megvan; a verziócímke (engine-version-text) csak élő motorral
          // jelenik meg, azt a k2-keret teszt ellenőrzi
          "engine-status-text",
          "btn-top-more",
          "select-target-machine",
          "btn-add-target",
          "engine-status",
          "btn-open-help",
        ]) {
          expect(has(id), id).toBe(true);
        }
        expect(has("btn-inspector-toggle")).toBe(v.inspector);
        expect(has("btn-inspector-dock")).toBe(v.inspector);
        expect(has("inspector-resizer")).toBe(v.inspector);
        expect(container.querySelector("#e2-inspector-pane") !== null).toBe(v.inspector);
        expect(document.documentElement.getAttribute("data-dock")).toBe(dock);
      });
    }
  }
});
