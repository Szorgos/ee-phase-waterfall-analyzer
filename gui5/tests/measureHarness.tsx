/**
 * F3: közös segéd a Mérés nézet tesztjeihez (a valódi komponensek: eszköztár, színpad, inspektor).
 * A fordítás forrása a generált `gui_i18n.js` (mint az alkalmazásban); a jsdom nem ad ResizeObserver-t.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import type { Root } from "react-dom/client";
import { expect } from "vitest";
import { MeasureInspector } from "@/views/measure/MeasureInspector";
import { readMeasurePrefs, useMeasureStore } from "@/views/measure/measureStore";
import { MeasureStage } from "@/views/measure/MeasureStage";
import { MeasureToolbar } from "@/views/measure/MeasureToolbar";
import { OFF_VIEWS, type MeasureViewId } from "@/views/measure/measureViews";

export function loadI18nAndRo(): void {
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  class RO {
    observe() {}
    disconnect() {}
    unobserve() {}
  }
  (globalThis as unknown as { ResizeObserver: unknown }).ResizeObserver = RO;
}

/** A felületen kikapcsolt nézet (vízesés) bekapcsolása a tesztfájlban: a kódja és az adatútja megmaradt, ezért a tesztjei is. */
export function enableView(view: MeasureViewId): void {
  OFF_VIEWS.delete(view);
}

/** A Mérés nézet saját állapota alapra (a tárolt beállítások nélkül), a megadott nézettel. */
export function resetMeasure(view: MeasureViewId = "response"): void {
  try {
    localStorage.removeItem("aqulify_measure_view");
  } catch {
    // jsdom: mindig van
  }
  useMeasureStore.setState({
    ...readMeasurePrefs(),
    view,
    // az oldal is tesztenként az alapállapotból indul (egy korábbi teszt az Eredmény oldalra válthat)
    page: "analysis",
    profileSavedKey: null,
    selectedPointId: null,
    hiddenPoints: {},
    names: {},
    channel: null,
    settingsOpen: false,
    eqOpen: null,
    helpOpen: false,
  });
}

export function renderMeasure(root: Root): void {
  act(() =>
    root.render(
      <>
        <MeasureToolbar />
        <MeasureStage />
        <MeasureInspector />
      </>
    )
  );
}

/** Elem a teljes dokumentumban (a menük és a dialógusok portálban vannak). */
export const q = (id: string) => document.querySelector(`[data-testid="${id}"]`) as HTMLElement | null;

export function click(el: HTMLElement | null): void {
  expect(el).not.toBeNull();
  act(() => {
    el!.dispatchEvent(new MouseEvent("click", { bubbles: true }));
  });
}

export async function clickAsync(el: HTMLElement | null): Promise<void> {
  expect(el).not.toBeNull();
  await act(async () => {
    el!.click();
  });
}

export function choose(el: HTMLElement | null, value: string): void {
  expect(el).not.toBeNull();
  act(() => {
    (el as HTMLSelectElement).value = value;
    el!.dispatchEvent(new Event("change", { bubbles: true }));
  });
}
