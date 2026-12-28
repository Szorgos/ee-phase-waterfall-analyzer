/**
 * apro-javitasok-2.test.tsx – 1–3. pont tesztjei:
 *  1. RestoreDialog: többsoros választógombok (aq-btn-multiline)
 *  2. Windows DoP / natív DSD: TopRightControls és GlobalBanners nem ír félrevezető „Élő analízis” / EQ APO figyelmeztetést
 *  3. Legjobb fokozat + kikapcsolt Csatornák modul: OutstagePanel megjeleníti a futó dither jelzősorát
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it } from "vitest";
import { GlobalBanners } from "@/components/GlobalBanners";
import { TopRightControls } from "@/components/TopRightControls";
import { RestoreDialog } from "@/components/dialogs/RestoreDialog";
import { isTierDitherOnly } from "@/dsp/outstageNeutral";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { DEFAULT_OUTSTAGE, useDspStore } from "@/store/dspStore";
import { useStreamerStore } from "@/store/streamerStore";
import { useSystemStore } from "@/store/systemStore";
import { OutstagePanel } from "@/views/sound/modules/OutstagePanel";

(globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

let host: HTMLDivElement | null = null;
let root: Root | null = null;

function mount(node: React.ReactNode): HTMLDivElement {
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
  act(() => {
    root!.render(node);
  });
  return host;
}

beforeEach(() => {
  useAppStore.setState({
    lang: "hu",
    connectionPhase: "connected",
    engineVersion: "5.6.0",
    sampleRate: 176400,
    outputRate: 176400,
    activeTargetId: "local",
    targets: [],
    audioOpts: null,
  });
  useStreamerStore.setState({ target: null });
  useSystemStore.setState({
    activeModal: null,
    lastStatus: null,
    dualInstallDismissed: true,
    errRepPrevDismissed: true,
    laSnoozed: true,
    laUndoSnapshot: null,
    laError: null,
  });
});

afterEach(() => {
  if (root) {
    act(() => {
      root!.unmount();
    });
    root = null;
  }
  host?.remove();
  host = null;
});

describe("1. RestoreDialog többsoros gombok", () => {
  it("mindkét gombon rajta van az aq-btn-multiline osztály (hu, de, el)", () => {
    for (const lang of ["hu", "de", "el"] as const) {
      useAppStore.setState({ lang });
      useSystemStore.setState({
        activeModal: "restore",
        restoreState: {
          pending: true,
          mode: "ask",
          parts: { chain: true, multi: true, audio: true },
          available: { chain: true, multi: true, audio: true },
        },
      });
      mount(<RestoreDialog />);
      const yesBtn = document.querySelector('[data-testid="btn-restore-yes"]');
      const defBtn = document.querySelector('[data-testid="btn-restore-default"]');
      expect(yesBtn?.classList.contains("aq-btn-multiline")).toBe(true);
      expect(defBtn?.classList.contains("aq-btn-multiline")).toBe(true);
      expect(yesBtn?.textContent).toContain(translate(lang, "restore.restoreHint"));
      expect(defBtn?.textContent).toContain(translate(lang, "restore.defaultHint"));
      act(() => {
        root!.unmount();
      });
      root = null;
      host?.remove();
      host = null;
    }
  });
});

describe("2. Windows DoP / natív DSD fejléc és sáv", () => {
  it("WASAPI DoP esetén nem „Élő analízis” és nem javasol EQ APO plugint", () => {
    useSystemStore.setState({
      lastStatus: {
        type: "status",
        platform: "windows",
        source: "WASAPI exclusive (DoP)",
        device: "USB DAC",
        dspActive: false,
        dspState: "active",
        sr: 176400,
        path: {
          transparent: true,
          dop: { want: true, active: true, dsd: "DSD64", native: false },
        },
      } as never,
    });

    const el = mount(
      <>
        <TopRightControls />
        <GlobalBanners />
      </>
    );

    const badge = el.querySelector('[data-testid="engine-status"]') as HTMLElement;
    const text = el.querySelector('[data-testid="engine-status-text"]') as HTMLElement;
    expect(text.textContent).toBe(translate("hu", "sig.live"));
    expect(badge.textContent).toContain("DSD64");
    expect(badge.textContent).not.toContain("analízis");
    expect(badge.getAttribute("title")).not.toContain("EQ APO");
    expect(badge.getAttribute("title")).toContain(translate("hu", "ao.asioDsdDop"));
    expect(badge.getAttribute("title")).toContain(translate("hu", "sig.bitperfect"));
    expect(el.querySelector('[data-testid="banner-win-apo"]')).toBeNull();
  });

  it("ASIO natív DSD esetén a buboréksúgó a natív DSD szöveget mutatja, APO sáv nincs", () => {
    useSystemStore.setState({
      lastStatus: {
        type: "status",
        platform: "windows",
        source: "ASIO (DSD)",
        device: "ASIO DAC",
        dspActive: false,
        dspState: "active",
        pluginExpected: true,
        sr: 352800,
        path: {
          transparent: true,
          dop: { want: true, active: true, dsd: "DSD128", native: true },
        },
      } as never,
    });

    const el = mount(
      <>
        <TopRightControls />
        <GlobalBanners />
      </>
    );

    const badge = el.querySelector('[data-testid="engine-status"]') as HTMLElement;
    expect(badge.getAttribute("title")).toContain(translate("hu", "ao.asioDsdNative"));
    expect(badge.getAttribute("title")).not.toContain("EQ APO");
    expect(el.querySelector('[data-testid="banner-win-apo"]')).toBeNull();
  });

  it("valódi Windows csak-analízis (DoP nélkül) esetén megmarad az analízis jelzés és az APO sáv", () => {
    useSystemStore.setState({
      lastStatus: {
        type: "status",
        platform: "windows",
        source: "WASAPI loopback",
        device: "USB DAC",
        dspActive: false,
        dspState: "notLoaded",
        pluginExpected: true,
        sr: 48000,
        path: { transparent: false, dop: { want: false, active: false } },
      } as never,
    });

    const el = mount(
      <>
        <TopRightControls />
        <GlobalBanners />
      </>
    );

    const badge = el.querySelector('[data-testid="engine-status"]') as HTMLElement;
    expect(badge.getAttribute("title")).toContain(translate("hu", "engine.analysisOnly"));
    expect(el.querySelector('[data-testid="banner-win-apo"]')).not.toBeNull();
  });
});

describe("3. Legjobb fokozat: kikapcsolt Csatornák modul melletti futó dither jelzése", () => {
  it("isTierDitherOnly pontosan a motor liveq::tierDitherOnly feltételét tükrözi", () => {
    const nonNeutral = { ...DEFAULT_OUTSTAGE, gainL: -1.5, dither: 2 };
    expect(isTierDitherOnly(false, "best", nonNeutral)).toBe(true);
    expect(isTierDitherOnly(true, "best", nonNeutral)).toBe(false);
    expect(isTierDitherOnly(false, "balanced", nonNeutral)).toBe(false);
    expect(isTierDitherOnly(false, "best", { ...nonNeutral, dither: 1 })).toBe(false);
    expect(isTierDitherOnly(false, "best", { ...DEFAULT_OUTSTAGE, dither: 2 })).toBe(false);
  });

  it("OutstagePanel megjeleníti a halk sort, ha Legjobb fokozatnál KI állás mellett fut a dither", () => {
    useDspStore.setState((s) => ({
      modules: { ...s.modules, outstage: false },
      outstage: { ...DEFAULT_OUTSTAGE, delayL: 1.2, dither: 2 },
      quality: {
        tier: "best",
        liveCapMs: 40,
        live: { ms: 15, modes: { eq: 0, subsonic: 0, mono: 0, loudness: 2, limiterOversampling: 0 }, overrides: [] },
      } as never,
    }));

    const el = mount(<OutstagePanel />);
    const note = el.querySelector('[data-testid="os-best-dither-off-note"]');
    expect(note).not.toBeNull();
    expect(note?.textContent).toBe(translate("hu", "os.bestDitherWhileOff"));
  });

  it("OutstagePanel nem jeleníti meg a sort, ha a modul be van kapcsolva vagy nem Legjobb fokozat", () => {
    useDspStore.setState((s) => ({
      modules: { ...s.modules, outstage: true },
      outstage: { ...DEFAULT_OUTSTAGE, delayL: 1.2, dither: 2 },
      quality: {
        tier: "best",
        liveCapMs: 40,
        live: { ms: 15, modes: { eq: 0, subsonic: 0, mono: 0, loudness: 2, limiterOversampling: 0 }, overrides: [] },
      } as never,
    }));

    const el = mount(<OutstagePanel />);
    expect(el.querySelector('[data-testid="os-best-dither-off-note"]')).toBeNull();
  });
});
