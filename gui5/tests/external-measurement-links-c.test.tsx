/**
 * Mérési források C lépés tesztjei:
 * - az `ExternalMeasurementLinks` komponens a valódi 4 forrásból álló listát rendereli
 *   (Crinacle-grafikon, Rtings fejhallgató-tesztek, Reference Audio Analyzer, squig.link)
 *   és megjeleníti a 2. döntés rövid mondatát;
 * - minden gombra kattintva az `openExternalUrl()` hívódik meg a megfelelő címmel;
 * - az `ImportAutoEqDialog` Online fülén megjelenik a linklista szakasz magyarul és angolul is.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import {
  EXTERNAL_MEASUREMENT_SOURCES,
  ExternalMeasurementLinks,
} from "@/components/dialogs/ExternalMeasurementLinks";
import { ImportAutoEqDialog } from "@/components/dialogs/ImportAutoEqDialog";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import * as nativeBridge from "@/ws/nativeBridge";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const EXPECTED_SOURCES = [
  { id: "crinacle", url: "https://graph.hangout.audio/", hu: "Crinacle-grafikon", en: "Crinacle graphs" },
  { id: "rtings", url: "https://www.rtings.com/headphones", hu: "Rtings fejhallgató-tesztek", en: "Rtings headphone reviews" },
  { id: "raa", url: "https://reference-audio-analyzer.pro/en/", hu: "Reference Audio Analyzer", en: "Reference Audio Analyzer" },
  { id: "squiglink", url: "https://squig.link/", hu: "squig.link", en: "squig.link" },
] as const;

describe("Mérési források C lépés: ExternalMeasurementLinks", () => {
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
    useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
    useSystemStore.setState({ activeModal: null, toasts: [], lastStatus: null });
  });

  afterEach(async () => {
    await act(async () => {
      root.unmount();
    });
    container.remove();
    document.body.innerHTML = "";
    vi.restoreAllMocks();
  });

  it("a valódi 4 forrást és a jogi megjegyzést rendereli magyarul és angolul", async () => {
    expect(EXTERNAL_MEASUREMENT_SOURCES).toHaveLength(4);
    expect(EXTERNAL_MEASUREMENT_SOURCES.map((s) => s.id)).toEqual(EXPECTED_SOURCES.map((s) => s.id));
    expect(EXTERNAL_MEASUREMENT_SOURCES.map((s) => s.url)).toEqual(EXPECTED_SOURCES.map((s) => s.url));

    await act(async () => {
      root.render(<ExternalMeasurementLinks t={(k, v) => translate("hu", k, v)} />);
    });

    const section = document.querySelector('[data-testid="ext-measurement-links"]');
    expect(section).not.toBeNull();
    expect(section!.textContent).toContain("További mérések a forrás oldalán");
    expect(section!.querySelector('[data-testid="ext-measurement-links-note"]')?.textContent).toBe(
      "A mérési adat a mérőé. Ezek a linkek a forrás oldalát nyitják meg a böngészőben."
    );
    const buttons = Array.from(section!.querySelectorAll<HTMLButtonElement>("button"));
    expect(buttons).toHaveLength(4);
    for (const s of EXPECTED_SOURCES) {
      const btn = section!.querySelector<HTMLButtonElement>(`[data-testid="ext-src-${s.id}"]`);
      expect(btn).not.toBeNull();
      expect(btn!.textContent).toBe(s.hu);
      expect(btn!.getAttribute("title")).toBe(s.url);
    }

    // Angol nyelv
    await act(async () => {
      root.render(<ExternalMeasurementLinks t={(k, v) => translate("en", k, v)} />);
    });
    expect(section!.textContent).toContain("More measurements on the source site");
    expect(section!.querySelector('[data-testid="ext-measurement-links-note"]')?.textContent).toBe(
      "Measurement data belongs to the measurer. These links open the source site in your browser."
    );
    for (const s of EXPECTED_SOURCES) {
      expect(section!.querySelector(`[data-testid="ext-src-${s.id}"]`)?.textContent).toBe(s.en);
    }
  });

  it("minden linkre kattintva az openExternalUrl hívódik meg a pontos címmel (mély link nélkül)", async () => {
    const spy = vi.spyOn(nativeBridge, "openExternalUrl").mockImplementation(() => {});

    await act(async () => {
      root.render(<ExternalMeasurementLinks t={(k, v) => translate("hu", k, v)} />);
    });

    for (const s of EXPECTED_SOURCES) {
      const btn = document.querySelector<HTMLButtonElement>(`[data-testid="ext-src-${s.id}"]`);
      expect(btn).not.toBeNull();
      await act(async () => {
        btn!.click();
      });
      expect(spy).toHaveBeenLastCalledWith(s.url);
    }
    expect(spy).toHaveBeenCalledTimes(4);
  });

  it("az ImportAutoEqDialog Online fülén megjelenik, és a natív híd aetherOpenUrl-jét is meghívja", async () => {
    const nativeOpen = vi.fn();
    window.aetherOpenUrl = nativeOpen;
    window.AqulifyImport = {} as NonNullable<Window["AqulifyImport"]>;
    window.AUTOEQ_GLOBAL_INDEX = [
      { name: "Test Model", path: "oratory1990/over-ear/Test%20Model", source: "oratory1990" },
    ];

    try {
      await act(async () => {
        root.render(<ImportAutoEqDialog />);
      });
      await act(async () => {
        useSystemStore.setState({ activeModal: "importAutoEq" });
      });

      const section = document.querySelector('[data-testid="ext-measurement-links"]');
      expect(section).not.toBeNull();
      expect(section!.textContent).toContain("További mérések a forrás oldalán");

      const squigBtn = section!.querySelector<HTMLButtonElement>('[data-testid="ext-src-squiglink"]')!;
      await act(async () => {
        squigBtn.click();
      });
      expect(nativeOpen).toHaveBeenCalledTimes(1);
      expect(nativeOpen).toHaveBeenCalledWith("https://squig.link/");
    } finally {
      delete window.aetherOpenUrl;
    }
  });
});
