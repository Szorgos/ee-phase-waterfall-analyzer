import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import {
  RoomCorrectionDialog,
  roomMeasureErrorText,
} from "@/components/dialogs/RoomCorrectionDialog";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { EMPTY_RESERVE_HISTORY } from "@/utils/loadAdvisor";
import { GeneralTab } from "@/views/settings/GeneralTab";
import { LoadAdvisorCard } from "@/views/settings/LoadAdvisorCard";
import { PlayerTab, asioErrorReason } from "@/views/settings/PlayerTab";

vi.mock("@/ws/session", async (importOriginal) => {
  const actual = await importOriginal<typeof import("@/ws/session")>();
  return {
    ...actual,
    sendEngineMessage: vi.fn(),
    changeTargetAndReconnect: vi.fn(),
    reconnectEngineNow: vi.fn(),
  };
});

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

let container: HTMLDivElement;
let root: Root;

const INITIAL_SYS = useSystemStore.getState();
const INITIAL_TOOLS = useToolsStore.getState();

beforeAll(() => {
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
});

beforeEach(() => {
  useAppStore.setState({
    lang: "hu",
    connectionPhase: "connected",
    activeTargetId: "local",
  });
  useSystemStore.setState(
    {
      ...INITIAL_SYS,
      audioCaps: { player: true, exclusive: true, asio: true, asioDrivers: [{ id: "d1", name: "DAC ASIO" }] },
      audioOpts: { ...INITIAL_SYS.audioOpts, exclusive: true, asio: true, loadAdvisor: true },
      lastStatus: null,
      laReserveHistory: EMPTY_RESERVE_HISTORY,
      activeModal: null,
      toasts: [],
    },
    true,
  );
  useToolsStore.setState(INITIAL_TOOLS, true);
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(async () => {
  await act(async () => root.unmount());
  container.remove();
  vi.restoreAllMocks();
});

describe("V3 kis javítókör – három felületi hiba és translate-visszaesések", () => {
  it("1. Általános fül: a kártya címe és az első mező felirata különbözik (hu és en), a cím végén nincs kettőspont", async () => {
    await act(async () => root.render(<GeneralTab readOnly={false} isRemote={false} />));

    const checkCard = (expectedHeading: string, expectedLabel: string) => {
      const sel = container.querySelector<HTMLSelectElement>('[data-testid="settings-restore-mode"]')!;
      expect(sel).not.toBeNull();
      // Az elfogadott terv szerint a beállítás sora egy címes csoportban áll (a kártyán belül)
      const card = sel.closest(".aq-set-group")!;
      expect(card.closest(".aq-card")).not.toBeNull();
      const heading = card.querySelector(":scope > h3")!.textContent!.trim();
      const fieldLabel = sel.closest("label")!.querySelector("span")!.textContent!.trim();
      expect(heading).toBe(expectedHeading);
      expect(fieldLabel).toBe(expectedLabel);
      expect(heading).not.toBe(fieldLabel);
      expect(heading.endsWith(":")).toBe(false);
    };

    checkCard("Indítás és bezárás", "Indításkor:");

    await act(async () => useAppStore.setState({ lang: "en" }));
    checkCard("Startup and closing", "On startup:");
  });

  it("2. Terhelés kártya: a la2.helperFallback szövegében nincs „tartalék” (hu) / „reserve” (en), a CPU-tartalék felirat megmarad", async () => {
    const huText = translate("hu", "la2.helperFallback");
    const enText = translate("en", "la2.helperFallback");
    expect(huText.toLowerCase()).not.toContain("tartalék");
    expect(enText.toLowerCase()).not.toContain("reserve");

    useSystemStore.getState().ingestServerMessage({
      type: "status",
      platform: "linux",
      sr: 48000,
      loadAdvisor: {
        v: 2,
        phase: "watch",
        where: "dsp",
        reserve: { decoder: 0.8, dsp: 0.45 },
        helperFallback: true,
      },
    } as never);

    await act(async () => root.render(<LoadAdvisorCard readOnly={false} />));

    const fallbackEl = container.querySelector('[data-testid="la-helper-fallback"]')!;
    expect(fallbackEl).not.toBeNull();
    expect(fallbackEl.textContent).toBe(huText);
    expect(fallbackEl.textContent!.toLowerCase()).not.toContain("tartalék");
    // A CPU-tartalék felirat változatlanul megvan a kártyán
    expect(container.textContent).toContain("Tartalék");

    await act(async () => useAppStore.setState({ lang: "en" }));
    expect(fallbackEl.textContent).toBe(enText);
    expect(fallbackEl.textContent!.toLowerCase()).not.toContain("reserve");
  });

  it("3. PlayerTab ASIO-hibaszöveg: ismeretlen hibakódnál nem mutat nyers ao.asioErr_ kulcsot (hu és en)", async () => {
    useSystemStore.getState().ingestServerMessage({
      type: "status",
      platform: "windows",
      sr: 48000,
      path: {
        asio: {
          active: false,
          fallback: true,
          error: "custom_driver_fault_99",
        },
      },
    } as never);

    await act(async () => root.render(<PlayerTab readOnly={false} isRemote={false} />));

    const tabTextHu = container.textContent ?? "";
    expect(tabTextHu).not.toContain("ao.asioErr_");
    expect(tabTextHu).toContain("Az ASIO nem indult el");
    expect(tabTextHu).toContain("hibakód: custom_driver_fault_99");

    await act(async () => useAppStore.setState({ lang: "en" }));
    const tabTextEn = container.textContent ?? "";
    expect(tabTextEn).not.toContain("ao.asioErr_");
    expect(tabTextEn).toContain("ASIO did not start");
    expect(tabTextEn).toContain("error code: custom_driver_fault_99");

    // Ismert kódnál a lefordított ok jelenik meg, „other” kódnál sincs nyers {code} helyőrző
    expect(asioErrorReason("hu", "init_failed")).toContain("a meghajtó nem indult el");
    expect(asioErrorReason("hu", "other")).toBe("hibakód: other");
    expect(asioErrorReason("en", "other")).toBe("error code: other");
  });

  it("3b. RoomCorrectionDialog: a térképezett és az ismeretlen mérési hibakódok sem mutatnak nyers rw. kulcsot", async () => {
    const mappedCodes = [
      "NOT_IMPLEMENTED",
      "BUSY",
      "UNAUTHORIZED",
      "NO_INPUT_DEVICE",
      "MIC_no_device",
      "MIC_busy",
      "MIC_permission",
      "MIC_format",
      "MIC_TOO_QUIET",
      "MIC_CLIPPING",
      "NOISY_ROOM",
      "NO_SIGNAL",
      "PLAYBACK_FAILED",
      "INVALID_CAL",
    ];
    for (const code of mappedCodes) {
      for (const lang of ["hu", "en"] as const) {
        const text = roomMeasureErrorText(lang, code);
        expect(text, `${lang}:${code}`).not.toMatch(/^rw\./);
        expect(text, `${lang}:${code}`).not.toBe(code);
        expect(text.length, `${lang}:${code}`).toBeGreaterThan(3);
      }
    }

    useSystemStore.setState({ activeModal: "roomCorrection" });
    useToolsStore.setState((prev) => ({
      room: { ...prev.room, step: 3, measureError: "UNKNOWN_SWEEP_42" },
    }));

    await act(async () => root.render(<RoomCorrectionDialog />));
    const dialog = document.querySelector('[data-testid="dialog-room-correction"]')!;
    expect(dialog).not.toBeNull();
    const alert = dialog.querySelector('[role="alert"]')!;
    expect(alert).not.toBeNull();
    expect(alert.textContent).toBe("Mérési hiba (UNKNOWN_SWEEP_42).");
    expect(alert.textContent).not.toContain("rw.");

    await act(async () => useAppStore.setState({ lang: "en" }));
    expect(alert.textContent).toBe("Measurement error (UNKNOWN_SWEEP_42).");
  });
});
