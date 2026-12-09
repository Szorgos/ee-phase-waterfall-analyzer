import { beforeEach, describe, expect, it, vi } from "vitest";

const sent: unknown[] = [];
vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: unknown) => {
    sent.push(msg);
  },
  sendEngineBinary: () => {},
  subscribeEqResponse: () => () => {},
  subscribeSpectrum: () => () => {},
}));

import { effectiveEqMode, isMaxQualityOverride, parseMaxQuality, useDspStore } from "./dspStore";

describe("„Legjobb minőség” (state.maxQuality)", () => {
  beforeEach(() => {
    sent.length = 0;
    useDspStore.setState({ maxQuality: null, eqMode: 0, hasEngineState: false });
  });

  it("beolvasás: hiányzó vagy hibás mező null, az ismeretlen nevek kimaradnak, a sorrend rögzített", () => {
    expect(parseMaxQuality(undefined)).toBeNull();
    expect(parseMaxQuality({ overrides: ["eq"] })).toBeNull();
    expect(parseMaxQuality({ on: "1" })).toBeNull();
    expect(parseMaxQuality({ on: 0, overrides: [] })).toEqual({ on: false, overrides: [] });
    expect(parseMaxQuality({ on: 1, overrides: ["dither", "x", "eq", "subsonic"] })).toEqual({
      on: true,
      overrides: ["subsonic", "eq", "dither"],
    });
  });

  it("a fő state beállítja, a zóna-state (maxQuality nélkül) nem törli", () => {
    const ingest = useDspStore.getState().ingestServerMessage;
    ingest({ type: "state", reason: "full", eqMode: 0, maxQuality: { on: 1, overrides: ["eq", "loudness"] } });
    let s = useDspStore.getState();
    expect(s.maxQuality).toEqual({ on: true, overrides: ["eq", "loudness"] });
    expect(s.eqMode).toBe(0); // a mentett mód marad
    expect(effectiveEqMode(s)).toBe(3); // a futó mód SPM
    expect(isMaxQualityOverride(s, "eq")).toBe(true);
    expect(isMaxQualityOverride(s, "limiter")).toBe(false);

    ingest({ type: "state", reason: "zone", zone: 2, eqMode: 1 });
    s = useDspStore.getState();
    expect(s.maxQuality).toEqual({ on: true, overrides: ["eq", "loudness"] });

    ingest({ type: "state", reason: "sync", eqMode: 1, maxQuality: { on: 0, overrides: [] } });
    s = useDspStore.getState();
    expect(effectiveEqMode(s)).toBe(1);
    expect(isMaxQualityOverride(s, "eq")).toBe(false);
  });

  it("régebbi motor (nincs maxQuality): a kapcsoló nem küld semmit", () => {
    useDspStore.getState().setMaxQuality(true);
    expect(sent).toEqual([]);
    expect(useDspStore.getState().maxQuality).toBeNull();
  });

  it("a kapcsoló set_max_quality üzenetet küld seq-kel; kikapcsoláskor a felülírási lista üres", () => {
    useDspStore.setState({ maxQuality: { on: false, overrides: [] } });
    useDspStore.getState().setMaxQuality(true);
    const seq1 = useDspStore.getState().lastEqSeq;
    expect(sent).toEqual([{ type: "set_max_quality", val: 1, seq: seq1 }]);
    expect(useDspStore.getState().maxQuality?.on).toBe(true);

    useDspStore.setState({ maxQuality: { on: true, overrides: ["eq"] } });
    useDspStore.getState().setMaxQuality(false);
    expect(sent[1]).toEqual({ type: "set_max_quality", val: 0, seq: useDspStore.getState().lastEqSeq });
    expect(useDspStore.getState().maxQuality).toEqual({ on: false, overrides: [] });
  });
});
