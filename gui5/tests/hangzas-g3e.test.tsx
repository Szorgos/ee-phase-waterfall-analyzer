/**
 * G3e (asztali újradizájn, Hangzás nézet): mért, cél- és várható görbe Convolver mellett. A várható görbe a betöltött
 * szűrő mintáiból SZÁMÍTOTT nagyságmenettel készül; ha a szűrő mintái nincsenek a felületen, ezt a felirat kimondja.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it } from "vitest";
import { computeEqTargetOverlay } from "@/dsp/eqTargetOverlay";
import { makeLogGrid } from "@/dsp/headphoneTarget";
import type { DecodedIr } from "@/dsp/irBinary";
import { saveCurrentRoomAsProfile } from "@/dsp/importApply";
import { irResponseCurve, magnitudeDbAt } from "@/dsp/irResponse";
import { readProfileTarget, roomMeasurementTarget } from "@/dsp/profileTarget";
import { useAppStore } from "@/store/appStore";
import { heldIrIfLive, holdIrForProfile, PROFILE_TARGET_ADOPTED_KEY, useDspStore } from "@/store/dspStore";
import { useTargetOverlayStore } from "@/store/targetOverlayStore";
import { useToolsStore } from "@/store/toolsStore";
import { EqSpectrumCanvas } from "@/views/sound/EqSpectrumCanvas";
import { SoundStatusRow } from "@/views/sound/SoundStatusRow";
import type { MeasurementResultMessage } from "@/ws/protocol";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const INITIAL_DSP = useDspStore.getState();
const INITIAL_TOOLS = useToolsStore.getState();
const SR = 48000;

function impulse(gain: number, n = 64): Float32Array {
  const a = new Float32Array(n);
  a[0] = gain;
  return a;
}

function ir(channels: Float32Array[], name = "szoba.wav"): DecodedIr {
  return { name, sr: SR, channels, frames: channels[0]!.length };
}

const meta = (i: DecodedIr) => ({ name: i.name, sr: i.sr, channels: i.channels.length, frames: i.frames }) as never;

function roomResult(): MeasurementResultMessage {
  const freqs = makeLogGrid(20, 20000, 12);
  return {
    type: "measurement_result",
    channel: "both",
    snr_db: 42,
    peak_db: -8,
    recommended_preamp_db: -3,
    speaker_low_cutoff_hz: 38,
    point_count: 1,
    points: [],
    freqs,
    measured_dbs: freqs.map((f) => 75 + (f < 100 ? 6 : 0)),
    target_dbs: freqs.map(() => 0),
    bands: [],
  };
}

let container: HTMLDivElement;
let root: Root;
const q = (id: string) => document.querySelector<HTMLElement>(`[data-testid="${id}"]`);

beforeAll(() => {
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  (window as unknown as { AQ_I18N: unknown }).AQ_I18N = sandbox.window.AQ_I18N;
});

beforeEach(() => {
  localStorage.clear();
  useDspStore.setState(INITIAL_DSP, true);
  useToolsStore.setState(INITIAL_TOOLS, true);
  act(() => useTargetOverlayStore.getState().resetForTests());
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  holdIrForProfile(null);
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
  holdIrForProfile(null);
});

describe("G3e: a szűrő számított nagyságmenete", () => {
  it("egységimpulzus: 0 dB minden frekvencián; fele akkora: −6,02 dB", () => {
    const f = [20, 100, 1000, 10000, 20000];
    for (const v of magnitudeDbAt(impulse(1), SR, f)) expect(v).toBeCloseTo(0, 6);
    for (const v of magnitudeDbAt(impulse(0.5), SR, f)) expect(v).toBeCloseTo(-6.0206, 3);
  });

  it("kétmintás átlagoló: a nagyság 2·cos(ω/2), a képlet szerint", () => {
    const two = new Float32Array([1, 1, 0, 0]);
    const [a, b, c] = magnitudeDbAt(two, SR, [1000, 12000, 20000]);
    const expected = (f: number) => 20 * Math.log10(2 * Math.cos((Math.PI * f) / SR));
    expect(a).toBeCloseTo(expected(1000), 4);
    expect(b).toBeCloseTo(expected(12000), 4);
    expect(c).toBeCloseTo(expected(20000), 4);
  });

  it("hosszú szűrőnél mély frekvencián is pontos (késleltetett impulzus: 0 dB)", () => {
    const long = new Float32Array(262144);
    long[200000] = 1;
    for (const v of magnitudeDbAt(long, SR, [20, 31.5, 63, 1000])) expect(Math.abs(v)).toBeLessThan(0.01);
  });

  it("a Nyquist fölött és érvénytelen frekvencián nem ad hamis értéket", () => {
    expect(magnitudeDbAt(impulse(1), SR, [0, -5, 24000, 30000])).toEqual([-120, -120, -120, -120]);
  });

  it("oldalak: 1 csatorna mindkettőre, 2 csatorna bal és jobb, 4 csatornánál az egyenes ágak", () => {
    const grid = [100, 1000];
    const st = ir([impulse(1), impulse(0.5)]);
    expect(irResponseCurve(st, "L", grid)!.db[0]).toBeCloseTo(0, 5);
    expect(irResponseCurve(st, "R", grid)!.db[0]).toBeCloseTo(-6.0206, 3);
    expect(irResponseCurve(st, "both", grid)!.db[0]).toBeCloseTo(-3.0103, 3);
    expect(irResponseCurve(ir([impulse(0.5)]), "R", grid)!.db[1]).toBeCloseTo(-6.0206, 3);
    const ts = ir([impulse(1), impulse(0.1), impulse(0.1), impulse(0.25)]);
    expect(irResponseCurve(ts, "L", grid)!.db[0]).toBeCloseTo(0, 5);
    expect(irResponseCurve(ts, "R", grid)!.db[0]).toBeCloseTo(-12.0412, 3);
    // Ugyanarra a szűrőre és rácsra egyszer számol
    expect(irResponseCurve(ts, "R", grid)).toBe(irResponseCurve(ts, "R", grid));
  });
});

describe("G3e: várható görbe Convolver mellett", () => {
  const base = () => ({
    slots: ["builtin:room_flat", null, null],
    activeSlot: 0,
    tolerance: "normal" as const,
    norm: "1k" as const,
    tiltDbPerOct: 0,
    libraryItems: [],
    remoteCurves: {},
    room: { result: roomResult(), target: "room_flat" as never, bassDb: 0, trebleDb: 0, kneeHz: 200 },
    ownHpCurve: null,
    activeEqBands: [],
    eqSplit: false,
    eqActiveChannel: "L" as const,
    eqEnabled: false,
    sampleRate: SR,
  });

  it("a várható görbe a mért és a szűrő összege; szűrő nélkül a mért görbe", () => {
    const plain = computeEqTargetOverlay(base());
    expect(plain.expectedSource).toBe("eq");
    // Mélyvágó „szűrő”: 100 Hz alatt −6 dB, fölötte 0 dB
    const withFilter = computeEqTargetOverlay({
      ...base(),
      filterResponse: (grid) => ({ freq: grid.slice(), db: grid.map((f) => (f < 100 ? -6 : 0)) }),
    });
    expect(withFilter.mode).toBe("expected");
    expect(withFilter.expectedSource).toBe("filter");
    const f = withFilter.expected!.freq;
    const at = (hz: number) => f.findIndex((x) => x >= hz);
    // A mérés 100 Hz alatt +6 dB-lel magasabb; a szűrő éppen ezt veszi vissza
    expect(plain.expected!.expectedDb[at(40)]! - plain.expected!.expectedDb[at(1000)]!).toBeCloseTo(6, 1);
    expect(withFilter.expected!.expectedDb[at(40)]! - withFilter.expected!.expectedDb[at(1000)]!).toBeCloseTo(0, 1);
    // A mért görbe maga nem változik
    expect(withFilter.expected!.measuredNormDb).toEqual(plain.expected!.measuredNormDb);
  });

  it("a szűrő mintái csak akkor számítanak, ha a motorban tényleg az a szűrő van betöltve", () => {
    const mine = ir([impulse(1), impulse(1)]);
    holdIrForProfile(mine);
    expect(heldIrIfLive(meta(mine))).toBe(mine);
    expect(heldIrIfLive(meta(ir([impulse(1), impulse(1)], "masik.wav")))).toBeNull();
    expect(heldIrIfLive({ ...(meta(mine) as object), frames: 128 } as never)).toBeNull();
    expect(heldIrIfLive(null)).toBeNull();
    holdIrForProfile(null);
    expect(heldIrIfLive(meta(mine))).toBeNull();
  });

  it("a grafikon felirata megmondja, miből áll a várható görbe, és ha nincs adat a szűrőről", () => {
    const mine = ir([impulse(0.5), impulse(0.5)]);
    act(() => {
      useToolsStore.getState().loadSavedMeasurement(roomResult());
      useTargetOverlayStore.getState().setSlotTarget(0, "builtin:room_flat");
    });
    act(() => root.render(<EqSpectrumCanvas />));
    expect(q("eq-target-expected-text")!.textContent).toBe("Várható: mért + EQ");

    // Convolver szól, de a szűrő mintái nincsenek a felületen (profilból vagy másik kliensről töltve)
    act(() =>
      useDspStore.setState({
        modules: { ...useDspStore.getState().modules, eq: false, convolver: true },
        ir: meta(mine),
      })
    );
    expect(q("eq-target-expected-text")!.textContent).toContain("nincs adat");
    expect(q("eq-target-expected-text")!.textContent).not.toContain("mért + szűrő");

    // A szűrőt a felületről töltötték be: számított görbe, kimondva, hogy nem visszamért
    holdIrForProfile(mine);
    act(() => useDspStore.setState({ ir: { ...(meta(mine) as object) } as never }));
    expect(q("eq-target-expected-text")!.textContent).toBe("Várható: mért + szűrő (számított, nem visszamért)");

    // Convolver kikapcsolva: újra az EQ-s felirat
    act(() =>
      useDspStore.setState({ modules: { ...useDspStore.getState().modules, eq: true, convolver: false } })
    );
    expect(q("eq-target-expected-text")!.textContent).toBe("Várható: mért + EQ");
  });
});

describe("G3d pótlás: a szobakorrekcióból mentett profil célja", () => {
  const connectEngine = () => {
    localStorage.setItem(PROFILE_TARGET_ADOPTED_KEY, "1");
    act(() => useDspStore.setState({ hasEngineState: true, presetsDoc: { version: 1, active: null, presets: {} } }));
  };
  const setRoom = (target: string, bassDb: number, trebleDb: number) =>
    act(() => {
      useToolsStore.getState().loadSavedMeasurement(roomResult());
      useToolsStore.setState({
        room: { ...useToolsStore.getState().room, target: target as never, bassDb, trebleDb, kneeHz: 160 },
      });
    });

  it("a megnevezhető szobai céllal indul, és a grafikon rögtön ezt mutatja", () => {
    expect(roomMeasurementTarget({ target: "room_balanced", bassDb: 4, trebleDb: -3, kneeHz: 160 })).toEqual({
      id: "builtin:room_balanced",
      kind: "room",
    });
    connectEngine();
    setRoom("room_balanced", 4, -3);
    let name = "";
    act(() => {
      name = saveCurrentRoomAsProfile("Szoba teszt");
    });
    const entry = useDspStore.getState().presetsDoc.presets[name]!;
    expect(entry.kind).toBe("room");
    expect(readProfileTarget(entry)).toEqual({ id: "builtin:room_balanced", kind: "room" });
    expect(useDspStore.getState().presetsDoc.active).toBe(name);
    expect(useTargetOverlayStore.getState().slots).toEqual(["builtin:room_balanced", null, null]);
  });

  it("kézzel állított vagy hangzást megőrző célnál cél nélkül marad, és az állapotsor kimondja", () => {
    expect(roomMeasurementTarget({ target: "room_balanced", bassDb: 5, trebleDb: -3, kneeHz: 160 })).toBeNull();
    expect(roomMeasurementTarget({ target: "room_preserve", bassDb: 0, trebleDb: 0, kneeHz: 160 })).toBeNull();
    connectEngine();
    act(() => useTargetOverlayStore.getState().setSlotTarget(0, "builtin:room_warm"));
    setRoom("room_preserve", 0, 0);
    let name = "";
    act(() => {
      name = saveCurrentRoomAsProfile("Szoba megorzo");
    });
    expect(useDspStore.getState().presetsDoc.presets[name]!.target).toBeUndefined();
    expect(useTargetOverlayStore.getState().slots).toEqual([null, null, null]);
    act(() => root.render(<SoundStatusRow />));
    expect(q("sound-status-target")).toBeNull();
    expect(q("sound-status-target-none")!.textContent).toContain("nincs célja");
  });
});