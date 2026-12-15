/**
 * soundQuality.test.ts – parseQualityState, setQualityTier, undoQualityTier tesztek (M6)
 */
import { describe, it, expect, vi, beforeEach } from "vitest";

// A WS-session mockja: a valódi kódot hívjuk, csak a küldést fogjuk el
vi.mock("@/ws/session", () => ({
  sendEngineMessage: vi.fn(),
  getWsSession: vi.fn().mockReturnValue(null),
}));

import { sendEngineMessage } from "@/ws/session";
import { useDspStore } from "./dspStore";
import { useSystemStore } from "./systemStore";
import type { QualityState } from "@/ws/protocol";

// ----- parseQualityState (az ingestServerMessage-en keresztül) -----

const VALID_QUALITY: QualityState = {
  tier: "balanced",
  undo: false,
  liveCapMs: 30,
  live: {
    ms: 18.5,
    overrides: ["eq"],
    modes: { eq: 2, loudness: 0, mono: 0, subsonic: 0, limiterOversampling: 0 },
  },
  player: {
    ms: 25.0,
    ownChain: true,
    modes: { eq: 2, loudness: 0, mono: 0, subsonic: 0, limiterOversampling: 2 },
  },
  notImplemented: [],
};

function resetStore() {
  useDspStore.setState({ quality: null });
}

describe("parseQualityState – érvényes adat", () => {
  beforeEach(resetStore);

  it("feltölti a quality állapotot egy hello-state válaszból", () => {
    useDspStore.getState().ingestServerMessage({ type: "state", quality: VALID_QUALITY } as never);
    const q = useDspStore.getState().quality!;
    expect(q.tier).toBe("balanced");
    expect(q.undo).toBe(false);
    expect(q.live.ms).toBe(18.5);
    expect(q.live.overrides).toContain("eq");
    expect(q.live.modes.eq).toBe(2);
    expect(q.player.ownChain).toBe(true);
    expect(q.player.modes.limiterOversampling).toBe(2);
    expect(q.notImplemented).toHaveLength(0);
  });

  it("custom tier-t is elfogad", () => {
    useDspStore.getState().ingestServerMessage({
      type: "state",
      quality: { ...VALID_QUALITY, tier: "custom" },
    } as never);
    expect(useDspStore.getState().quality?.tier).toBe("custom");
  });
});

describe("parseQualityState – hiányos adat", () => {
  beforeEach(resetStore);

  it("null marad, ha a quality hiányzik a state-ből", () => {
    useDspStore.getState().ingestServerMessage({ type: "state" } as never);
    expect(useDspStore.getState().quality).toBeNull();
  });

  it("null marad, ha a tier érvénytelen", () => {
    useDspStore.getState().ingestServerMessage({
      type: "state",
      quality: { ...VALID_QUALITY, tier: "ultra" },
    } as never);
    expect(useDspStore.getState().quality).toBeNull();
  });

  it("alapértelmezett módokkal tölt fel, ha a live.modes hiányzik", () => {
    // A parseQualityState védelmi: ha modes hiányzik, 0-s alapértékekkel tölt fel (nem null)
    const noModes = { ...VALID_QUALITY, live: { ms: 10, overrides: [] } };
    useDspStore.getState().ingestServerMessage({
      type: "state",
      quality: noModes,
    } as never);
    const q = useDspStore.getState().quality;
    expect(q).not.toBeNull();
    expect(q?.live.modes.eq).toBe(0);
    expect(q?.live.ms).toBe(10);
  });
});

// ----- setQualityTier -----

describe("setQualityTier", () => {
  beforeEach(() => {
    resetStore();
    vi.clearAllMocks();
  });

  it("nem küld üzenetet, ha quality null (régi motor)", () => {
    useDspStore.getState().setQualityTier("best");
    expect(sendEngineMessage).not.toHaveBeenCalled();
  });

  it("optimista állapotfrissítés + üzenet küldése", () => {
    useDspStore.setState({ quality: { ...VALID_QUALITY } });
    useDspStore.getState().setQualityTier("best");
    const q = useDspStore.getState().quality!;
    expect(q.tier).toBe("best");
    expect(q.undo).toBe(true);
    expect(sendEngineMessage).toHaveBeenCalledWith({ type: "set_quality_tier", tier: "best" });
  });

  it("low fokozatra is működik", () => {
    useDspStore.setState({ quality: { ...VALID_QUALITY } });
    useDspStore.getState().setQualityTier("low");
    expect(useDspStore.getState().quality?.tier).toBe("low");
    expect(sendEngineMessage).toHaveBeenCalledWith({ type: "set_quality_tier", tier: "low" });
  });
});

// ----- undoQualityTier -----

describe("undoQualityTier", () => {
  beforeEach(() => {
    resetStore();
    vi.clearAllMocks();
  });

  it("nem küld üzenetet, ha quality null", () => {
    useDspStore.getState().undoQualityTier();
    expect(sendEngineMessage).not.toHaveBeenCalled();
  });

  it("nem küld üzenetet, ha undo false", () => {
    useDspStore.setState({ quality: { ...VALID_QUALITY, undo: false } });
    useDspStore.getState().undoQualityTier();
    expect(sendEngineMessage).not.toHaveBeenCalled();
  });

  it("elküldi az undo_quality_tier üzenetet, ha undo true", () => {
    useDspStore.setState({ quality: { ...VALID_QUALITY, undo: true } });
    useDspStore.getState().undoQualityTier();
    expect(sendEngineMessage).toHaveBeenCalledWith({ type: "undo_quality_tier" });
  });

  it("optimista: undo false-ra áll vissza", () => {
    useDspStore.setState({ quality: { ...VALID_QUALITY, undo: true } });
    useDspStore.getState().undoQualityTier();
    expect(useDspStore.getState().quality?.undo).toBe(false);
  });
});

// ----- F1: updateAudioOpts után get_state lekérdezés, hogy quality.tier frissüljön -----

describe("updateAudioOpts → quality.tier frissítés (F1)", () => {
  beforeEach(() => {
    resetStore();
    vi.clearAllMocks();
  });

  it("set_audio_opts után az audio_opts visszaigazolásakor elküldi a get_state üzenetet is", () => {
    useDspStore.setState({ quality: { ...VALID_QUALITY, tier: "low" } });
    useSystemStore.getState().updateAudioOpts({ liveUpsampleEngine: "fft64" });

    let calls = vi.mocked(sendEngineMessage).mock.calls.map((c) => c[0] as { type: string });
    expect(calls.at(-1)?.type).toBe("set_audio_opts");

    useSystemStore.getState().ingestServerMessage({
      type: "audio_opts",
      opts: { liveUpsampleEngine: "fft64" },
    } as never);

    calls = vi.mocked(sendEngineMessage).mock.calls.map((c) => c[0] as { type: string });
    expect(calls.some((c) => c.type === "get_state")).toBe(true);
  });
});
