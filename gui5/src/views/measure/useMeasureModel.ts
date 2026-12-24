import { useCallback } from "react";
import { useChartView } from "@/components/chart/ChartRangeButton";
import type { Range } from "@/components/chart/chartRange";
import { translate } from "@/i18n";
import type { RoomAnalysisEntry } from "@/dsp/roomAnalysis";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import type { MeasurementIrChannel, MeasurementPointSummary } from "@/ws/protocol";
import { useMeasureStore } from "@/views/measure/measureStore";
import {
  availableGroups,
  channelsFor,
  isViewAvailable,
  resolveView,
  viewRequests,
  type MeasureViewId,
  type ViewParams,
  type ViewRequest,
} from "@/views/measure/measureViews";
import { SPECTROGRAM_CHART_ID, spectrogramAsk, spectrogramAxes, windowOfView } from "@/views/measure/spectrogramRange";

export type T = (key: string, vars?: Record<string, string | number>) => string;

export function useT(): T {
  const lang = useAppStore((s) => s.lang);
  return useCallback((key, vars) => translate(lang, key, vars), [lang]);
}

/** Az elemzési hibakódok felirata (a motor és a felület kódjai). */
export const ANALYSIS_ERROR_KEY: Record<string, string> = {
  IR_NOT_FOUND: "room.an.errNotFound",
  BUSY: "room.an.errBusy",
  INVALID_PARAMS: "room.an.errParams",
  INVALID_KIND: "room.an.errParams",
  UNAUTHORIZED: "rw.errUnauthorized",
  NOT_IMPLEMENTED: "rw.notImplemented",
  ANALYSIS_FAILED: "room.an.errFailed",
  TIMEOUT: "room.an.errTimeout",
  NOT_SENT: "room.an.errNotSent",
};

export function analysisErrorText(t: T, code: string): string {
  const key = ANALYSIS_ERROR_KEY[code];
  return key ? t(key) : t("room.an.errGeneric", { code });
}

export interface MeasureModel {
  connected: boolean;
  caps: readonly string[];
  view: MeasureViewId;
  groups: ReturnType<typeof availableGroups>;
  points: readonly MeasurementPointSummary[];
  /** A kijelölt pont (alapból a legutóbbi). */
  selectedId: number | null;
  visibleIds: ReadonlySet<number>;
  channels: MeasurementIrChannel[];
  channel: MeasurementIrChannel;
  params: ViewParams;
  requests: ViewRequest[];
  entries: Array<RoomAnalysisEntry | undefined>;
  /** A pont sorszáma (1-től) a listában. */
  pointNo: (id: number) => number;
  /** A pont neve: a felhasználó adta, vagy „N. pont”. */
  pointName: (id: number) => string;
  /** Van-e a pontok között megtartott impulzusválasz. */
  anyIr: boolean;
}

/**
 * A Mérés nézet közös, származtatott állapota (eszköztár, színpad, inspektor és az automatikus elemzés). `only`: egy önálló nézet
 * saját modellje, függetlenül attól, mi látszik a színpadon; `specX`: a Spektrogram frekvenciatartománya, ha azt a fölötte álló
 * grafikon adja.
 */
export function useMeasureModel(only?: MeasureViewId, specX?: Range): MeasureModel {
  const t = useT();
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const caps = useDspStore((s) => s.caps);
  const room = useToolsStore((s) => s.room);
  const m = useMeasureStore();

  const view = only ?? resolveView(m.view, caps);
  const specView = useChartView(SPECTROGRAM_CHART_ID, spectrogramAxes(specX));
  const points = room.points;
  const channels = channelsFor(room.result?.channel);
  const channel = m.channel && channels.includes(m.channel) ? m.channel : channels[0]!;
  const visibleIds = new Set(points.filter((p) => !m.hiddenPoints[p.id]).map((p) => p.id));
  const selectedId = points.some((p) => p.id === m.selectedPointId)
    ? m.selectedPointId
    : (points[points.length - 1]?.id ?? null);
  const params: ViewParams = {
    channel,
    phaseMin: m.phaseMin,
    phaseExcess: m.phaseExcess,
    gdMin: m.gdMin,
    gdExcess: m.gdExcess,
    windowMs: m.windowMs,
    cycles: m.cycles,
    bands: m.bands,
    spec: spectrogramAsk(windowOfView(specView)),
    csdBand: m.csdBand,
  };
  const requests = isViewAvailable(view, caps) ? viewRequests(view, points, visibleIds, selectedId, params, caps) : [];
  const entries = requests.map((r) => room.analysis[r.key]);
  const pointNo = (id: number) => points.findIndex((p) => p.id === id) + 1;
  const pointName = (id: number) => m.names[id] ?? t("meas.pointName", { n: pointNo(id) });

  return {
    connected,
    caps,
    view,
    groups: availableGroups(caps),
    points,
    selectedId,
    visibleIds,
    channels,
    channel,
    params,
    requests,
    entries,
    pointNo,
    pointName,
    anyIr: points.some((p) => p.has_ir),
  };
}

/** A nézet kérései közül az első, amelyhez még nincs bejegyzés (az automatikus elemzés ezt kéri). */
export function nextMissing(requests: readonly ViewRequest[], analysis: Record<string, RoomAnalysisEntry>): ViewRequest | null {
  return requests.find((r) => !analysis[r.key]) ?? null;
}
