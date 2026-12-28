/**
 * S2c: 1 Hz-es mélyvágás a Mélyvágás paneljén (csak „subsonic_1hz” képességgel, csak elengedéskor küld) és a mérés utáni
 * „Védő mélyvágás” javaslat (alkalmazás, visszavonás, a motor állapotából jövő felirat).
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import {
  clampSubsonicHz,
  readSubsonicUndo,
  SUBSONIC_UNDO_STORAGE_KEY,
  subsonicRecommendation,
  subsonicRecState,
} from "@/dsp/subsonic";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import { CorrectionPanel } from "@/views/measure/CorrectionPanel";
import { useT } from "@/views/measure/useMeasureModel";
import { SubsonicPanel } from "@/views/sound/modules/SubsonicPanel";
import type { MeasurementResultMessage } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

beforeAll(() => {
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
});

let host: HTMLDivElement;
let root: Root;
let send: ReturnType<typeof vi.spyOn>;

beforeEach(() => {
  localStorage.clear();
  useAppStore.setState({ lang: "hu" });
  useDspStore.setState({
    caps: [],
    modules: { ...useDspStore.getState().modules, mono: false },
    monoBass: { subsonicHz: 0, amount: 0, freqHz: 100, mode: 0, subMode: 0 },
    monoRuntime: null,
    monoPresetPrev: null,
    subsonicUndo: null,
    subsonicEngineHz: null,
  });
  send = vi.spyOn(wsSession, "sendEngineMessage").mockReturnValue(true);
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
});

afterEach(() => {
  act(() => root.unmount());
  host.remove();
  vi.restoreAllMocks();
});

const q = (id: string) => host.querySelector<HTMLElement>(`[data-testid="${id}"]`);
const setMonoCalls = () =>
  send.mock.calls.map((c) => c[0] as { type: string; subsonic?: number }).filter((m) => m.type === "set_mono");
/** Csúszka mozgatása, ahogy a böngésző teszi (React onChange az input eseményre). */
const drag = (el: HTMLInputElement, v: number) =>
  act(() => {
    Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, String(v));
    el.dispatchEvent(new Event("input", { bubbles: true }));
  });
const release = (el: HTMLElement) => act(() => el.dispatchEvent(new Event("pointerup", { bubbles: true })));
const engineState = (monoBass: Record<string, number>) =>
  act(() => useDspStore.getState().ingestServerMessage({ type: "state", monoBass } as never));

describe("S2c: segédfüggvények", () => {
  it("javaslat a mérésből, a kisebbik alsó ponttal; 0 vagy hiány: nincs", () => {
    const base = { speaker_low_cutoff_hz: 63.5, speaker_low_cutoff_left_hz: 113.3, speaker_low_cutoff_right_hz: 50.4 };
    expect(subsonicRecommendation({ ...base, recommended_subsonic_hz: 36 })).toEqual({ hz: 36, lowHz: 50.4 });
    expect(subsonicRecommendation({ ...base, recommended_subsonic_hz: 0 })).toBeNull();
    expect(subsonicRecommendation({ speaker_low_cutoff_hz: 55 })).toBeNull();
    expect(subsonicRecommendation(null)).toBeNull();
  });
  it("állapot a javaslathoz képest, és a motor szabálya szerinti szorítás", () => {
    expect([subsonicRecState(39, 39), subsonicRecState(45, 39), subsonicRecState(20, 39), subsonicRecState(0, 39)]).toEqual([
      "set",
      "higher",
      "lower",
      "off",
    ]);
    expect([clampSubsonicHz(0), clampSubsonicHz(-5), clampSubsonicHz(9.4), clampSubsonicHz(33.6), clampSubsonicHz(61)]).toEqual([
      0, 0, 10, 34, 60,
    ]);
  });
});

describe("S2c: 1 Hz-es mélyvágás a panelen", () => {
  it("képesség nélkül a régi választó marad, 1 Hz-es vezérlő nincs", () => {
    act(() => root.render(<SubsonicPanel />));
    expect(q("select-mono-subsonic")).not.toBeNull();
    expect(q("subsonic-1hz")).toBeNull();
  });

  it("képességgel: húzás közben nem küld, elengedéskor egyszer; ki/be a legutóbbi értékkel", () => {
    useDspStore.setState({ caps: ["subsonic_1hz"], monoBass: { subsonicHz: 20, amount: 0, freqHz: 100, mode: 0, subMode: 0 } });
    act(() => root.render(<SubsonicPanel />));
    expect(q("select-mono-subsonic")).toBeNull();
    const range = q("range-mono-subsonic") as HTMLInputElement;
    drag(range, 25);
    drag(range, 31);
    drag(range, 33);
    expect(setMonoCalls()).toHaveLength(0);
    expect(q("subsonic-shown")?.textContent).toBe("33 Hz");
    release(range);
    expect(setMonoCalls()).toHaveLength(1);
    expect(setMonoCalls()[0]).toMatchObject({ type: "set_mono", subsonic: 33 });
    release(range);
    expect(setMonoCalls()).toHaveLength(1); // nincs új érték: nem küld újra

    act(() => q("subsonic-toggle")?.click());
    expect(setMonoCalls().at(-1)).toMatchObject({ subsonic: 0 });
    expect((q("range-mono-subsonic") as HTMLInputElement).value).toBe("33"); // kikapcsolva is a legutóbbi érték látszik
    act(() => q("subsonic-toggle")?.click());
    expect(setMonoCalls().at(-1)).toMatchObject({ subsonic: 33 });
  });
});

function Correction() {
  const t = useT();
  return <CorrectionPanel t={t} />;
}

describe("S2c: Védő mélyvágás javaslat a korrekciós panelen", () => {
  const result = (rec?: number) =>
    ({
      type: "measurement_result",
      channel: "left",
      bands: [],
      speaker_low_cutoff_hz: 55,
      ...(rec === undefined ? {} : { recommended_subsonic_hz: rec }),
    }) as unknown as MeasurementResultMessage;
  const show = (rec?: number) => {
    useToolsStore.setState((s) => ({ room: { ...s.room, result: result(rec) } }));
    act(() => root.render(<Correction />));
  };

  it("képesség nélkül vagy hiányzó javaslat-mezőnél nincs kártya; 0-s javaslatnál M3/M4 kártya látszik", () => {
    show(39);
    expect(q("subsonic-rec")).toBeNull();
    act(() => useDspStore.setState({ caps: ["subsonic_1hz"] }));
    act(() => useToolsStore.setState((s) => ({ room: { ...s.room, result: result(0) } })));
    expect(q("subsonic-rec")?.getAttribute("data-state")).toBe("m4");
    act(() => useToolsStore.setState((s) => ({ room: { ...s.room, result: result() } })));
    expect(q("subsonic-rec")).toBeNull();
  });

  it("M6 alkalmazás, állapot csak a motorból, visszavonás pontosan a korábbira (újratöltés után is)", () => {
    useDspStore.setState({ caps: ["subsonic_1hz"], monoBass: { subsonicHz: 25, amount: 0, freqHz: 100, mode: 0, subMode: 1 } });
    engineState({ subsonicHz: 25, amount: 0, freqHz: 100, mode: 0, subMode: 1 });
    show(39);
    expect(q("subsonic-rec-state")?.textContent).toContain("39 Hz");
    expect(q("subsonic-rec-state")?.textContent).toContain("55 Hz");
    expect(q("subsonic-rec-state")?.textContent).toContain("25 Hz");

    act(() => q("btn-subsonic-rec-apply")?.click());
    expect(setMonoCalls().at(-1)).toMatchObject({ subsonic: 39, subMode: 1 });
    expect(send.mock.calls.at(-1)?.[0]).toEqual({ type: "get_state" });
    // A motor még nem erősítette meg: nem írja ki, hogy 39 Hz be van kapcsolva
    expect(q("subsonic-rec-state")?.textContent).not.toContain("Már be van kapcsolva: 39 Hz");
    expect(readSubsonicUndo()).toEqual({ subsonicHz: 25, subMode: 1, appliedHz: 39 });

    engineState({ subsonicHz: 39, amount: 0, freqHz: 100, mode: 0, subMode: 1 });
    expect(q("subsonic-rec-state")?.textContent).toContain("39 Hz");
    expect(q("subsonic-rec-state")?.textContent).toContain("megegyezik");
    expect(q("btn-subsonic-rec-apply")).toBeNull();
    expect(q("btn-subsonic-rec-undo")?.textContent).toContain("25 Hz");

    // Újratöltés: a pillanatkép a tárolóból jön vissza
    expect(localStorage.getItem(SUBSONIC_UNDO_STORAGE_KEY)).not.toBeNull();
    act(() => useDspStore.setState({ subsonicUndo: readSubsonicUndo(), monoBass: { subsonicHz: 39, amount: 0, freqHz: 100, mode: 0, subMode: 0 } }));
    act(() => q("btn-subsonic-rec-undo")?.click());
    expect(setMonoCalls().at(-1)).toMatchObject({ subsonic: 25, subMode: 1 });
    expect(localStorage.getItem(SUBSONIC_UNDO_STORAGE_KEY)).toBeNull();
    expect(q("btn-subsonic-rec-undo")).toBeNull();
  });
});
