/**
 * A vízesés tartományváltása: az új kérés nem várja meg a régi választ (a motor a régit SUPERSEDED-del leváltja).
 * Minden más elemzésnél marad, hogy egyszerre egy kérés fut.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage } from "@/ws/protocol";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const sent: ClientMessage[] = [];
vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: ClientMessage) => {
    sent.push(msg);
    return true;
  },
  sendEngineBinary: () => true,
  changeLanguageAndSync: () => {},
  changeTargetAndReconnect: () => {},
}));

import { replacesRunning, type RoomAnalysisEntry } from "@/dsp/roomAnalysis";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import { renderMeasure, resetMeasure } from "./measureHarness";

const POINT = 1;
/** Egy másik tartomány kulcsa: a nézet egyik gyorsgombjáé sem. */
const OTHER_BAND = `${POINT}:left:csd-b30-300`;
const pending = (req: string): RoomAnalysisEntry => ({ req, status: "pending", result: null, error: null });

describe("replacesRunning", () => {
  it("csak ugyanannak a pontnak és csatornának a másik tartományú vízesését váltja le", () => {
    expect(replacesRunning("1:left:csd-b20-20000", "1:left:csd-b10-200")).toBe(true);
    expect(replacesRunning("1:left:csd", "1:left:csd-b10-200")).toBe(true);
    expect(replacesRunning("1:left:csd-b10-200", "1:left:csd-b10-200")).toBe(false);
    expect(replacesRunning("1:left:csd-b20-20000", "11:left:csd-b10-200")).toBe(false);
    expect(replacesRunning("1:left:csd-b20-20000", "1:right:csd-b10-200")).toBe(false);
    expect(replacesRunning("1:left:csd-b20-20000", "1:left:etc")).toBe(false);
    expect(replacesRunning("1:left:spectrogram-b20-20000", "1:left:spectrogram-b10-200")).toBe(false);
  });
});

describe("az automatikus elemzés a vízesésnél", () => {
  let container: HTMLDivElement;
  let root: Root;

  beforeAll(() => {
    class RO {
      observe() {}
      disconnect() {}
      unobserve() {}
    }
    (globalThis as unknown as { ResizeObserver: unknown }).ResizeObserver = RO;
  });
  beforeEach(() => {
    vi.useFakeTimers();
    sent.length = 0;
    useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
    useDspStore.setState({ caps: ["library", "room_analysis"] });
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
  });
  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    vi.useRealTimers();
  });

  const csdRequests = () => sent.filter((m) => m.type === "analysis_request" && m.kind === "csd");
  function open(analysis: Record<string, RoomAnalysisEntry>) {
    useToolsStore.setState((prev) => ({
      room: {
        ...prev.room,
        channel: "both",
        result: { channel: "both", point_count: 1 } as never,
        pointCount: 1,
        points: [{ id: POINT, snr_db: 40, peak_db: -10, has_ir: true }],
        analysis,
        measureError: null,
        sweepRunning: false,
      },
    }));
    resetMeasure("csd");
    renderMeasure(root);
  }

  /** A tartomány állítása után rövid nyugalom jön (a gépelés nem küld betűnként kérést); ennél jóval több telik el. */
  const settle = () => act(() => void vi.advanceTimersByTime(2000));

  it("ha a másik tartomány még számolódik, az új kérés a rövid nyugalom után megy, a régit nem várja meg, és csak egyszer", () => {
    open({ [OTHER_BAND]: pending("regi") });
    expect(csdRequests()).toHaveLength(0);
    settle();
    expect(csdRequests()).toHaveLength(1);
    expect(useToolsStore.getState().room.analysis[OTHER_BAND]?.status).toBe("pending");
    renderMeasure(root);
    settle();
    expect(csdRequests()).toHaveLength(1);
  });

  it("ha más pont, más csatorna vagy más fajta számolódik, a kérés megvárja", () => {
    for (const key of ["2:left:csd-b30-300", `${POINT}:right:csd-b30-300`, `${POINT}:left:etc`]) {
      open({ [key]: pending("regi") });
      settle();
      expect(csdRequests()).toHaveLength(0);
    }
    open({ [OTHER_BAND]: pending("regi"), [`${POINT}:left:etc`]: pending("masik") });
    settle();
    expect(csdRequests()).toHaveLength(0);
  });
});
