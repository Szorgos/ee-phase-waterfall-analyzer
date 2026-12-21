/**
 * Közös fázis 20 Hz-es alsó határa (tulajdonosi döntés 2026-12-21; terv: `_eszkozok/terv-kozos-fazis-30hz-2026-12-21.md`):
 *  - a felület kérése 20 Hz (a motor alapértéke szándékosan 50 marad);
 *  - a motor VALÓDI kimenete 20 Hz-es kérésre (`fixtures/excess-common-b1.json` `b13c20`, a test_room B1.3c20 szobája):
 *    a sáv és a sávcsík 20 Hz-től indul, a javítható sáv 50 Hz alá is lenyúlik;
 *  - rövid sweepnél a motor 30 Hz-et küld a params.band_lo-ban: a felület azt használja, nem a kérését;
 *  - a valódi inspektor és nézet a 20 Hz-es sávot mutatja;
 *  - a súgóban nincs „50 Hz”; a simítás súgója kimondja, hogy a szakaszok 30 Hz-től tehetők (a sávja marad 30 Hz).
 */
import fs from "node:fs";
import path from "node:path";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { AnalysisExcessCommonResult, ClientMessage, MeasurementPointSummary } from "@/ws/protocol";

(globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const sent: ClientMessage[] = [];
vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: ClientMessage) => {
    sent.push(msg);
    return true;
  },
  sendEngineBinary: () => true,
  changeLanguageAndSync: () => {},
  changeTargetAndReconnect: () => {},
  switchToClassicUi: () => {},
}));

import {
  classifyExcessCommon,
  EXCESS_COMMON_CAP,
  EXCESS_CONST,
  EXCESS_REQUEST_BAND_LO_HZ,
  excessBandList,
  excessCommonKey,
  excessCommonRequest,
  type ExcessCommonEntry,
} from "@/dsp/excessCommon";
import { psViewBand } from "@/dsp/phaseSmooth";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { commonHelpLines } from "@/views/measure/CommonPhaseInspector";
import { stripSegments } from "@/views/measure/CommonPhaseView";
import { useMeasureStore } from "@/views/measure/measureStore";
import { MeasureInspector } from "@/views/measure/MeasureInspector";
import { MeasureStage } from "@/views/measure/MeasureStage";
import { phaseSmoothHelpLines } from "@/views/measure/PhaseSmoothPanel";
import { loadI18nAndRo, resetMeasure } from "./measureHarness";

const FX = JSON.parse(fs.readFileSync(path.resolve(__dirname, "fixtures/excess-common-b1.json"), "utf8")) as Record<
  "b13a" | "b13c20",
  AnalysisExcessCommonResult
>;
const R20 = FX.b13c20;
const tt = (key: string, vars?: Record<string, string | number>) => translate("hu", key, vars);
const t = (key: string, vars?: Record<string, string | number>) => translate("hu", key, vars);
const byTestId = (id: string) => document.querySelector<HTMLElement>(`[data-testid="${id}"]`);
const IDS = R20.point_ids;

/** A rövid sweep válasza: ugyanaz a motorkimenet, de a motor 30 Hz-et használt (params.band_lo = 30). */
function shortSweep(): AnalysisExcessCommonResult {
  const r = JSON.parse(JSON.stringify(R20)) as AnalysisExcessCommonResult;
  r.params = { ...r.params!, band_lo: EXCESS_CONST.shortSweepBandLoHz };
  r.correctable = r.correctable.filter(([, hi]) => hi > 30).map(([lo, hi]) => [Math.max(lo, 30), hi] as [number, number]);
  return r;
}

function putResult(res: AnalysisExcessCommonResult) {
  const request = excessCommonRequest("left", IDS, 500);
  const entry: ExcessCommonEntry = { req: "x1", request, status: "ok", result: { ...res, channel: "left" }, error: null, at: Date.now() };
  act(() =>
    useToolsStore.setState((s) => ({
      room: {
        ...s.room,
        points: IDS.map((id): MeasurementPointSummary => ({ id, snr_db: 40, peak_db: -6, channel: "left", has_ir: true })),
        pointCount: IDS.length,
        loadedFromFile: false,
        pointsSyncing: false,
        excessCommon: { [excessCommonKey(request)]: entry },
      },
    }))
  );
}

beforeAll(loadI18nAndRo);

let host: HTMLDivElement;
let root: Root;

beforeEach(() => {
  sent.length = 0;
  localStorage.clear();
  resetMeasure("excess_common");
  useMeasureStore.setState({ commonBandHi: 500, settingsOpen: false, helpOpen: false });
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "tools", toolsPage: "measure" });
  useDspStore.setState({ caps: ["library", "room_analysis", "room_phase", EXCESS_COMMON_CAP] });
  useSystemStore.setState({ activeModal: null });
  useToolsStore.setState((s) => ({
    room: { ...s.room, result: null, points: [], pointCount: 0, analysis: {}, excessCommon: {}, sweepRunning: false },
  }));
  vi.stubGlobal("ResizeObserver", class { observe() {} disconnect() {} });
  vi.stubGlobal("matchMedia", (query: string) => ({ matches: false, media: query, addEventListener() {}, removeEventListener() {} }));
  vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockReturnValue(null);
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
});

afterEach(async () => {
  await act(async () => root.unmount());
  host.remove();
  vi.restoreAllMocks();
  vi.unstubAllGlobals();
});

describe("Közös fázis: 20 Hz-es alsó határ", () => {
  it("a felület kérése 20 Hz, a kulcs lo20; a motor alapértéke 50 marad", () => {
    expect(EXCESS_REQUEST_BAND_LO_HZ).toBe(20);
    const req = excessCommonRequest("left", [3, 1, 2]);
    expect(req).toEqual({ channel: "left", pointIds: [1, 2, 3], bandLoHz: 20, bandHiHz: 500, cycles: 6 });
    expect(excessCommonKey(req)).toContain(":lo20:");
    expect(EXCESS_CONST.defaultBandLoHz).toBe(50);
  });

  it("a valódi kérés a felületről: band_lo 20", () => {
    act(() =>
      useToolsStore.setState((s) => ({
        room: {
          ...s.room,
          points: [1, 2, 3].map((id): MeasurementPointSummary => ({ id, snr_db: 40, peak_db: -6, channel: "left", has_ir: true })),
          pointCount: 3,
          loadedFromFile: false,
          pointsSyncing: false,
        },
      }))
    );
    // A kérést a nézet (MeasureStage) küldi, ahogy a B2b-ben
    act(() => root.render(<MeasureStage />));
    const req = sent.filter((m) => m.type === "analysis_request");
    expect(req.length).toBe(1);
    expect(req[0]).toMatchObject({ kind: "excess_common", point_ids: [1, 2, 3], band_lo: 20, band_hi: 500 });
  });

  it("a motor valódi kimenete: a sáv 20 Hz-től, a javítható sáv 50 Hz alá is lenyúlik", () => {
    expect(R20.params!.band_lo).toBe(20);
    const cls = classifyExcessCommon(R20, excessCommonRequest("left", IDS));
    expect(cls.thresholds).toMatchObject({ bandLoHz: 20, bandHiHz: 500, fromEngine: true });
    const first = R20.correctable[0]!;
    expect(first[0]).toBeLessThan(45);
    // Ugyanez a szoba 50 Hz-es kéréssel 50 Hz-nél kezdődik (b13a): a különbség a határ
    expect(FX.b13a.correctable[0]![0]).toBeGreaterThanOrEqual(50);
    const list = excessBandList(R20, cls);
    expect(list.bandLoHz).toBe(20);
    const segs = stripSegments(list, [EXCESS_CONST.fMinHz, EXCESS_CONST.fMaxHz], t);
    expect(segs[0]).toMatchObject({ loHz: 10, state: "outside" });
    expect(segs[0]!.hiHz).toBeLessThan(20);
    expect(segs[0]!.hiHz).toBeGreaterThan(19);
  });

  it("rövid sweep: a motor 30 Hz-et küld vissza, és a felület azt használja, nem a 20 Hz-es kérését", () => {
    const r = shortSweep();
    const cls = classifyExcessCommon(r, excessCommonRequest("left", IDS));
    expect(cls.thresholds.bandLoHz).toBe(30);
    cls.points.forEach((p, j) => {
      if (r.freq[j]! < 29.9) expect(p.state, `${r.freq[j]} Hz`).toBe("outside");
    });
    const segs = stripSegments(excessBandList(r, cls), [10, 20000], t);
    expect(segs[0]!.hiHz).toBeGreaterThan(29);
    expect(segs[0]!.hiHz).toBeLessThan(30);
  });

  it("a valódi inspektor: a javítható sáv 50 Hz alatt kezdődik", () => {
    putResult(R20);
    act(() => root.render(<MeasureInspector />));
    const text = byTestId("common-insp-summary")!.textContent!;
    const [lo, hi] = R20.correctable[0]!;
    expect(text).toContain(tt("phase.common.bands.range", { lo: Math.round(lo), hi: Math.round(hi) }));
  });

  it("a valódi nézet: a vizsgált sáv 20 Hz-től (rövid sweepnél 30-tól)", () => {
    putResult(R20);
    act(() => root.render(<MeasureStage />));
    act(() => byTestId("common-bands-toggle")!.click());
    expect(byTestId("common-band-outside")?.textContent).toContain(tt("phase.common.bands.outside", { lo: 20, hi: 500 }));
    putResult(shortSweep());
    act(() => root.render(<MeasureStage />));
    expect(byTestId("common-band-outside")?.textContent).toContain(tt("phase.common.bands.outside", { lo: 30, hi: 500 }));
  });

  it("a fázissimítás sávja marad 30 Hz-től, a súgó kimondja", () => {
    expect(psViewBand(500)).toEqual([30, 300]);
    const ps = phaseSmoothHelpLines(t).join("\n");
    expect(ps).toContain(tt("phase.smooth.help.band"));
    expect(tt("phase.smooth.help.band")).toMatch(/30/);
  });

  it("a súgó: nincs benne 50 Hz, a 20 Hz és a rövid sweep 30 Hz-e igen (hu és en)", () => {
    for (const lang of ["hu", "en"] as const) {
      const tl = (k: string, v?: Record<string, string | number>) => translate(lang, k, v);
      const help = commonHelpLines(tl, true).join("\n") + "\n" + tl("phase.common.bandHi.hint");
      expect(help, lang).not.toMatch(/50 Hz/);
      expect(help, lang).toMatch(/20 Hz/);
      expect(help, lang).toMatch(/30 Hz/);
    }
  });
});
