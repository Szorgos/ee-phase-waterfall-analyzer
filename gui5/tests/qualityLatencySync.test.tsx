// @vitest-environment jsdom
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it } from "vitest";
import { SoundQualityCard } from "@/views/sound/SoundQualityCard";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import type { EngineStateMessage } from "@/ws/protocol";

function makeQuality(ms: number) {
  return {
    tier: "custom" as const,
    undo: false,
    liveCapMs: 0,
    liveCap: { mode: "auto" as const, active: false, reason: "unavailable" as const, detection: false },
    live: {
      ms,
      overrides: [] as string[],
      modes: { eq: 3, loudness: 5, mono: 0, subsonic: 0, limiterOversampling: 22 },
    },
    player: {
      ms,
      ownChain: false,
      modes: { eq: 3, loudness: 5, mono: 0, subsonic: 0, limiterOversampling: 22 },
    },
    notImplemented: ["live_cap"],
  };
}

describe("SoundQualityCard és dspStore quality.live.ms szinkron", () => {
  let host: HTMLDivElement;
  let root: Root;

  beforeEach(() => {
    (globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT: boolean }).IS_REACT_ACT_ENVIRONMENT = true;
    host = document.createElement("div");
    document.body.appendChild(host);
    root = createRoot(host);
    useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
    useSystemStore.setState({ lastStatus: null });
    useDspStore.getState().resetEngineState();
  });

  afterEach(() => {
    act(() => root.unmount());
    host.remove();
  });

  it("átveszi a sync state üzenetből a friss quality.live.ms értéket (136 ms -> 0 ms)", () => {
    const initial: EngineStateMessage = {
      type: "state",
      reason: "full",
      modules: { eq: 1, limiter: 1 },
      quality: makeQuality(136.2),
    };
    act(() => {
      useDspStore.getState().ingestServerMessage(initial);
      root.render(<SoundQualityCard />);
    });
    expect(host.textContent).toContain("≈ 140 ms");

    // A motor minden modul kikapcsolása után sync state-et küld 0 ms késéssel
    const syncOff: EngineStateMessage = {
      type: "state",
      reason: "sync",
      modules: { eq: 0, limiter: 0 },
      quality: makeQuality(0),
    };
    act(() => {
      useDspStore.getState().ingestServerMessage(syncOff);
    });
    expect(useDspStore.getState().quality?.live.ms).toBe(0);
    expect(host.textContent).toContain("≈ 0 ms");
    expect(host.textContent).not.toContain("140 ms");
  });
});
