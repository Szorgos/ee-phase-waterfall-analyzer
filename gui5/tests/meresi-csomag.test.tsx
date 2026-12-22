/**
 * Mérési csomag: a mérőjel választható hossza és az ETC-csúcsok többletútja.
 * A valódi `useToolsStore`, `RoomCorrectionDialog` és Mérés nézet fut, a kimenő üzenetet és a kiírt szöveget nézzük.
 */
import fs from "node:fs";
import path from "node:path";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { AnalysisEtcResult, ClientMessage } from "@/ws/protocol";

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

import { RoomCorrectionDialog } from "@/components/dialogs/RoomCorrectionDialog";
import { extraPathMeters } from "@/dsp/roomAnalysis";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { click, loadI18nAndRo, q, renderMeasure, resetMeasure } from "./measureHarness";

const ETC = JSON.parse(
  fs.readFileSync(path.resolve(__dirname, "fixtures/room-analysis/etc_left.json"), "utf8")
) as AnalysisEtcResult;

type Room = ReturnType<typeof useToolsStore.getState>["room"];
const setRoom = (patch: Partial<Room>) =>
  act(() => useToolsStore.setState((prev) => ({ room: { ...prev.room, ...patch } })));
const ingest = (m: unknown) => act(() => useToolsStore.getState().ingestServerMessage(m as never));
const lastStart = () =>
  sent.filter((m) => m.type === "start_measurement").at(-1) as Extract<ClientMessage, { type: "start_measurement" }>;
const hint = () => q("room-sweep-len-hint")!.textContent!;

beforeAll(loadI18nAndRo);

let container: HTMLDivElement;
let root: Root;

beforeEach(() => {
  sent.length = 0;
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "tools", toolsPage: "measure" });
  useDspStore.setState({ caps: ["library", "room_analysis", "room_verify", "measure_sum"] });
  act(() => useToolsStore.getState().clearMeasurementPoints());
  setRoom({ step: 3, channel: "both", reverbMode: false, sweepSec: 3, sweepRunning: false, appendNextPoint: false });
  sent.length = 0;
});

afterEach(() => {
  act(() => useSystemStore.setState({ activeModal: null }));
  act(() => root.unmount());
  container.remove();
});

describe("A mérőjel hossza", () => {
  const open = () => {
    act(() => useSystemStore.setState({ activeModal: "roomCorrection" }));
    act(() => root.render(<RoomCorrectionDialog />));
  };

  it("alapból 3 s; a kiválasztott hossz megy ki a „Mérés” gombbal, és mérés közben nem állítható", () => {
    open();
    expect(q("room-sweep-len-3")!.getAttribute("aria-pressed")).toBe("true");
    act(() => useToolsStore.getState().startMeasurement());
    expect(lastStart().duration).toBe(3);
    setRoom({ sweepRunning: false });

    click(q("room-sweep-len-12"));
    expect(q("room-sweep-len-12")!.getAttribute("aria-pressed")).toBe("true");
    click(q("btn-room-start-sweep"));
    expect(lastStart().duration).toBe(12);
    expect("tail_sec" in lastStart()).toBe(false);
    expect((q("room-sweep-len-6") as HTMLButtonElement).disabled).toBe(true);
  });

  it("a hozzáfűzött, az ellenőrző és az összeg-mérés is a választott hosszal megy", () => {
    act(() => useToolsStore.getState().setRoomSweepSec(6));
    setRoom({ appendNextPoint: true });
    act(() => useToolsStore.getState().startMeasurement());
    expect(lastStart()).toMatchObject({ duration: 6, append: true });
    act(() => useToolsStore.getState().startMeasurement({ verify: true }));
    expect(lastStart()).toMatchObject({ duration: 6, verify: true });
    act(() => useToolsStore.getState().startMeasurement({ verify: true, sum: true }));
    expect(lastStart()).toMatchObject({ duration: 6, channel: "sum" });
  });

  it("„Zengés” mód: a hossz legalább 8 s, a hosszabb választás megmarad, és a felirat ezt mondja", () => {
    open();
    act(() => useToolsStore.getState().setRoomReverbMode(true));
    for (const [sec, out] of [[3, 8], [6, 8], [12, 12]] as const) {
      act(() => useToolsStore.getState().setRoomSweepSec(sec));
      if (sec < 8) expect(hint()).toContain("legalább 8 másodperces");
      else expect(hint()).toContain("kb. 8 másodperccel tart tovább"); // (12 − 8) · 2 csatorna
      act(() => useToolsStore.getState().startMeasurement());
      expect(lastStart()).toMatchObject({ duration: out, tail_sec: 4 });
      setRoom({ sweepRunning: false });
    }
  });

  it("a többletidő a csatornák számával nő", () => {
    open();
    expect(hint()).not.toContain("tovább");
    click(q("room-sweep-len-6"));
    expect(hint()).toContain("kb. 6 másodperccel tart tovább");
    setRoom({ channel: "left" });
    expect(hint()).toContain("kb. 3 másodperccel tart tovább");
    click(q("room-sweep-len-12"));
    expect(hint()).toContain("kb. 9 másodperccel tart tovább");
  });
});

describe("A visszaverődések többletútja", () => {
  const showPeaks = (peaks: Array<{ t_ms: number; db: number }>) => {
    const freqs = [20, 100, 1000, 10000, 20000];
    resetMeasure("etc");
    ingest({
      type: "measurement_result", channel: "left", freqs, measured_dbs: freqs.map(() => 0), target_dbs: freqs.map(() => 0),
      corrected_dbs: freqs.map(() => 0), bands: [], delay_ms: 0, inverted: false, snr_db: 40, point_count: 1,
      points: [{ id: 1, snr_db: 40, peak_db: -10, has_ir: true }],
    });
    renderMeasure(root);
    const req = sent.filter((m) => m.type === "analysis_request").at(-1) as { req?: string };
    ingest({ ...ETC, point_id: 1, req: req.req, peaks });
  };

  it("a számolás: t · 343 m/s, csak a fő csúcs után", () => {
    expect(extraPathMeters(10)).toBe(3.4);
    expect(extraPathMeters(0.5)).toBe(0.2);
    expect(extraPathMeters(0)).toBeNull();
    expect(extraPathMeters(-3)).toBeNull();
    expect(extraPathMeters(0.02)).toBeNull(); // 0,7 cm: a fő csúcs mintavételi szórása
    expect(extraPathMeters(NaN)).toBeNull();
  });

  it("a méter a visszaverődések mellett látszik, a fő és a korábbi csúcsnál nem; a magyarázat a többletutat mondja", () => {
    showPeaks([{ t_ms: -1.2, db: -25 }, { t_ms: 0, db: 0 }, { t_ms: 3, db: -6.9 }, { t_ms: 12.5, db: -13.1 }]);
    const text = q("room-an-peaks")!.textContent!;
    expect(text).toContain("-1.2 ms -25.0 dB · 0.0 ms 0.0 dB · 3.0 ms (+1.0 m) -6.9 dB · 12.5 ms (+4.3 m) -13.1 dB");
    expect(q("room-an-peaks-note")!.textContent).toContain("Nem a fal távolsága");
  });

  it("visszaverődés nélkül nincs magyarázat", () => {
    showPeaks([{ t_ms: 0, db: 0 }]);
    expect(q("room-an-peaks")!.textContent).toContain("0.0 ms 0.0 dB");
    expect(q("room-an-peaks-note")).toBeNull();
  });
});
