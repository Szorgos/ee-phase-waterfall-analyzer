/**
 * Az EQ-grafikon fázis- és késésvonala azt mutatja, ami az élő úton ténylegesen szól (tesztkör, J1).
 *
 * A fixtúra (`tesztkor/eq-response-linux-eq-be-fir.json`) a valódi Linux-motor eq_response-a, elszigetelt próbából
 * (P2b, 2026-12-14: saját PipeWire null-nyelőkkel, 48 kHz, három harangsáv 100 Hz +6 / 1 kHz −4 / 5 kHz +3 dB,
 * EQ BE, választott mód FIR). A késési korlát (30 ms) miatt az élő úton IIR fut: a válasz mode = 0, latency = 0, és a
 * fázis IIR-szerű. Ugyanebben a próbában EQ KI mellett FIR-nél mode = 1, latency = 6144 minta jött, azonos fázistömbbel.
 *
 * A hiba: a felület csak akkor használta a választ, ha a módja egyezett a választott móddal; különben helyben, a
 * választott (FIR) móddal számolt, és lapos fázist, 0 ms késést rajzolt, holott IIR szólt.
 */
import fs from "node:fs";
import path from "node:path";
import { beforeEach, describe, expect, it, vi } from "vitest";

vi.mock("@/ws/session", () => ({
  sendEngineMessage: vi.fn(),
  getWsSession: vi.fn().mockReturnValue(null),
}));

import { compileBands, evalCompiledAt, evalDisplayPoint } from "@/dsp/eqMath";
import { liveEqMode, useDspStore } from "@/store/dspStore";
import { sendEngineMessage } from "@/ws/session";
import type { EqBandPayload, EqResponseMessage, QualityState } from "@/ws/protocol";

const FIX = JSON.parse(
  fs.readFileSync(path.resolve(process.cwd(), "tests/tesztkor/eq-response-linux-eq-be-fir.json"), "utf8")
) as EqResponseMessage;

const band = (freq: number, gain: number, q: number): EqBandPayload => ({ type: 1, mode: 0, slope: 0, freq, gain, q, width: 4 });
const BANDS = [band(100, 6, 1), band(1000, -4, 2), band(5000, 3, 1)];
const SR = 48000;
const COMP = compileBands(BANDS, SR);
const FREQS = Array.from({ length: 60 }, (_, i) => 20 * Math.pow(1000, i / 59)); // 20 Hz – 20 kHz

const quality = (overrides: string[], eq: number): QualityState => ({
  tier: "custom",
  undo: false,
  liveCapMs: 30,
  live: { ms: 0, overrides, modes: { eq, loudness: 0, mono: 0, subsonic: 0, limiterOversampling: 0 } },
  player: { ms: 0, ownChain: false, modes: { eq: 1, loudness: 0, mono: 0, subsonic: 0, limiterOversampling: 0 } },
  notImplemented: [],
});

const maxAbsPhase = (resp: EqResponseMessage | null, mode: number) =>
  Math.max(...FREQS.map((f) => Math.abs(evalDisplayPoint(resp, COMP, f, SR, "L", mode).phaseDeg)));

describe("EQ-grafikon: a futó mód rajzolódik (fázis és késés)", () => {
  it("a fixtúra a motor válasza a korlát lelépése után: mode 0, latency 0, IIR-szerű fázis", () => {
    expect(FIX.type).toBe("eq_response");
    expect(FIX.mode).toBe(0);
    expect(FIX.latency).toBe(0);
    expect(FIX.freq?.length).toBe(256);
  });

  it("EQ BE, FIR választva, élő úton IIR: a fázisvonal hullámos (a motor IIR-fázisa), a késés nem a FIR 128 ms-a", () => {
    const st = { eqMode: 1, maxQuality: null, quality: quality(["eq"], 0) };
    const mode = liveEqMode(st);
    expect(mode).toBe(0);
    expect(maxAbsPhase(FIX, mode)).toBeGreaterThan(10);
    // a választott módtól függetlenül is: a válasz a mérvadó (régi hiba: a választott FIR miatt lapos lett)
    expect(maxAbsPhase(FIX, 1)).toBeGreaterThan(10);
    for (const f of FREQS) expect(Math.abs(evalDisplayPoint(FIX, COMP, f, SR, "L", 1).delayMs)).toBeLessThan(20);
  });

  it("EQ KI, FIR fut: lapos fázis és a FIR állandó késése (6144 minta = 128 ms)", () => {
    const fir: EqResponseMessage = { ...FIX, mode: 1, latency: 6144 };
    expect(maxAbsPhase(fir, 1)).toBe(0);
    for (const f of [100, 1000, 10000]) {
      expect(evalDisplayPoint(fir, COMP, f, SR, "L", 1).delayMs).toBeCloseTo(128, 5);
    }
  });

  it("P8: a késés vonala folytonos (a rácspontoknál sem ugrik), és a rácspontok között is változik", () => {
    const freqs = FIX.freq!;
    const at = (f: number) => evalDisplayPoint(FIX, COMP, f, SR, "L", 0).delayMs;
    for (let i = 1; i < freqs.length - 1; i++) {
      expect(Math.abs(at(freqs[i]! * (1 + 1e-7)) - at(freqs[i]! * (1 - 1e-7)))).toBeLessThan(1e-3);
    }
    // a 100 Hz-es sáv közelében meredek: a két rácspont közötti negyedek nem lehetnek egyformák (régen lépcső volt)
    const k = freqs.findIndex((f) => f > 80);
    const q = (x: number) => at(freqs[k]! * Math.pow(freqs[k + 1]! / freqs[k]!, x));
    expect(Math.abs(q(0.75) - q(0.25))).toBeGreaterThan(1e-4);
  });

  it("válasz nélkül a helyi számítás a futó módot követi (IIR-ben a helyi fázis, különben 0)", () => {
    expect(maxAbsPhase(null, 0)).toBeGreaterThan(10);
    expect(maxAbsPhase(null, 1)).toBe(0);
    // a helyi IIR-fázis és a motoré közel azonos (ugyanaz a három harangsáv)
    const f = 300;
    const loc = evalCompiledAt(COMP, f, SR).phaseDeg;
    expect(Math.abs(evalDisplayPoint(FIX, COMP, f, SR, "L", 0).phaseDeg - loc)).toBeLessThan(3);
  });

  it("liveEqMode: korlát nélkül a választott, „Legjobb minőség” alatt SPM, lelépésnél a lelépett mód", () => {
    expect(liveEqMode({ eqMode: 2, maxQuality: null, quality: null })).toBe(2);
    expect(liveEqMode({ eqMode: 2, maxQuality: null, quality: quality([], 2) })).toBe(2);
    expect(liveEqMode({ eqMode: 1, maxQuality: { on: true, overrides: [] }, quality: null })).toBe(3);
    expect(liveEqMode({ eqMode: 3, maxQuality: null, quality: quality(["eq"], 0) })).toBe(0);
  });
});

describe("EQ be/ki: friss görbe a lelépés változásakor", () => {
  beforeEach(() => vi.mocked(sendEngineMessage).mockClear());

  it("a motor state-je (sync, a lelépés megváltozott) után a felület új görbét kér, és a jelzés a lelépett módot adja", () => {
    // A motor a set_module_eq után akkor küld state-et a küldőnek, ha az élő út léptetése változott (ws_bridge.hpp,
    // a set_* kezelő vége); a felület a sávokat tartalmazó state-re get_eq_response-t küld (meglévő út).
    useDspStore.getState().ingestServerMessage({
      type: "state", reason: "sync", eqMode: 1, bands: [], quality: quality(["eq"], 0),
    } as never);
    const types = vi.mocked(sendEngineMessage).mock.calls.map((c) => (c[0] as { type: string }).type);
    expect(types).toContain("get_eq_response");
    expect(liveEqMode(useDspStore.getState())).toBe(0);
  });
});
