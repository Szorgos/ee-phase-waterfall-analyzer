import {
  analysisKey,
  kindForCurve,
  ROOM_ANALYSIS_CAP,
  ROOM_PHASE_CAP,
  type AnalysisOptions,
  type PhaseCurve,
} from "@/dsp/roomAnalysis";
import { EXCESS_COMMON_CAP } from "@/dsp/excessCommon";
import { DECAY_BANDS, ROOM_RESONANCES_CAP, ROOM_SPECTROGRAM_CAP, type DecayBand } from "@/dsp/noiseRing";
import type { AnalysisBands, AnalysisKind, MeasurementIrChannel, MeasurementPointSummary } from "@/ws/protocol";

/**
 * F3: az Eszközök › Mérés nézet szerkezete (terv 3.2): nézetcsoport (1. szint) → nézet (2. szint).
 * A nézet csak akkor jelenik meg, ha a motor tudja (`state.caps`); ha egy csoport minden nézete kiesik, a csoport sem
 * látszik. A Frekvenciamenet a `measurement_result`-ból rajzol, ehhez nem kell képesség.
 * B2b: a „Közös fázis” (`excess_common`) a több pont közös többletfázisa; a kérését nem a ponthoz kötött elemzés
 * (`viewRequests`), hanem a saját tárolóhelye (`room.excessCommon`) intézi.
 */
export type MeasureViewId =
  | "response"
  | "phase"
  | "group_delay"
  | "fdw"
  | "excess_common"
  | "etc"
  | "step"
  | "csd"
  | "spectrogram"
  | "noise"
  | "acoustics";
export type MeasureGroupId = "freq" | "time" | "decay" | "reverb";

export const MEASURE_GROUPS: ReadonlyArray<{ id: MeasureGroupId; views: readonly MeasureViewId[] }> = [
  { id: "freq", views: ["response", "phase", "group_delay", "fdw", "excess_common"] },
  { id: "time", views: ["etc", "step"] },
  { id: "decay", views: ["csd", "spectrogram", "noise"] },
  { id: "reverb", views: ["acoustics"] },
];

export const ALL_VIEWS: readonly MeasureViewId[] = MEASURE_GROUPS.flatMap((g) => g.views);

/** A nézethez szükséges motorképesség; `null`: nem kell. */
export const VIEW_CAP: Readonly<Record<MeasureViewId, string | null>> = {
  response: null,
  phase: ROOM_PHASE_CAP,
  group_delay: ROOM_PHASE_CAP,
  fdw: ROOM_PHASE_CAP,
  excess_common: EXCESS_COMMON_CAP,
  etc: ROOM_ANALYSIS_CAP,
  step: ROOM_ANALYSIS_CAP,
  csd: ROOM_ANALYSIS_CAP,
  spectrogram: ROOM_SPECTROGRAM_CAP,
  noise: ROOM_RESONANCES_CAP,
  acoustics: ROOM_ANALYSIS_CAP,
};

/** A nézet egy grafikonon több pontot mutat (a látható pontokat); a többi csak a kijelöltet (terv 3.5). */
export const MULTI_POINT: Readonly<Record<MeasureViewId, boolean>> = {
  response: false,
  phase: true,
  group_delay: true,
  fdw: true,
  // A pontokból egy közös görbe lesz; a pontok listáját a láthatóság adja (`excessCommonPointIds`)
  excess_common: false,
  etc: true,
  step: false,
  csd: false,
  spectrogram: false,
  noise: false,
  acoustics: false,
};

export function isViewAvailable(view: MeasureViewId, caps: readonly string[]): boolean {
  const cap = VIEW_CAP[view];
  return cap === null || caps.includes(cap);
}

/** A látható csoportok a nézeteikkel (a nem elérhető nézetek nélkül). */
export function availableGroups(caps: readonly string[]): Array<{ id: MeasureGroupId; views: MeasureViewId[] }> {
  return MEASURE_GROUPS.map((g) => ({ id: g.id, views: g.views.filter((v) => isViewAvailable(v, caps)) })).filter(
    (g) => g.views.length > 0
  );
}

/** A tárolt nézet, ha elérhető; különben a Frekvenciamenet (az mindig elérhető). */
export function resolveView(pref: MeasureViewId, caps: readonly string[]): MeasureViewId {
  return isViewAvailable(pref, caps) ? pref : "response";
}

export function groupOf(view: MeasureViewId): MeasureGroupId {
  return MEASURE_GROUPS.find((g) => g.views.includes(view))?.id ?? "freq";
}

/**
 * A terv négy oldala közül kettő elemző nézeteket mutat: az „Elemzés” a frekvencia- és az időtartomány nézeteit, a
 * „Lecsengés” a vízesést, a spektrogramot, a „Zaj vagy zengés” listát és az utózengési időket. A korábbi nézetcsoport
 * választó helyét ez a két oldal vette át: minden nézet elérhető maradt.
 */
export type ViewPage = "analysis" | "decay";
export const PAGE_GROUPS: Readonly<Record<ViewPage, readonly MeasureGroupId[]>> = {
  analysis: ["freq", "time"],
  decay: ["decay", "reverb"],
};
/** A Lecsengés oldal sorrendje a terv szerint: előbb a spektrogram, utána a vízesés. */
const DECAY_ORDER: readonly MeasureViewId[] = ["spectrogram", "csd", "noise", "acoustics"];

export function pageOfView(view: MeasureViewId): ViewPage {
  return PAGE_GROUPS.decay.includes(groupOf(view)) ? "decay" : "analysis";
}

/** Az oldal elérhető nézetei (a motor képességei szerint), a megjelenítés sorrendjében. */
export function pageViews(page: ViewPage, caps: readonly string[]): MeasureViewId[] {
  const views = availableGroups(caps)
    .filter((g) => PAGE_GROUPS[page].includes(g.id))
    .flatMap((g) => g.views);
  return page === "decay" ? [...views].sort((a, b) => DECAY_ORDER.indexOf(a) - DECAY_ORDER.indexOf(b)) : views;
}

/** Egy elemzési kérés egy pont egy görbéjéhez. */
export interface ViewRequest {
  pointId: number;
  /** A pont sorszáma a listában (0-tól): ebből jön a `--series-N` szín (pontonként állandó). */
  index: number;
  kind: AnalysisKind;
  key: string;
  curve?: PhaseCurve;
}

/** A nézet megjelenítési beállításai (az elemzés kéréséhez szükséges rész). */
export interface ViewParams {
  channel: MeasurementIrChannel;
  phaseMin: boolean;
  phaseExcess: boolean;
  gdMin: boolean;
  gdExcess: boolean;
  windowMs: number;
  cycles: number;
  bands: AnalysisBands;
  /** A Spektrogram beállított tartományához tartozó kérés; nélküle a teljes sáv. */
  spec?: { band: DecayBand; rangeMs: number };
  /** A Vízesés beállított tartományához tartozó kérés; nélküle a teljes sáv. */
  csd?: { band: DecayBand; rangeMs: number };
}

/** A Fázis / Csoportkésleltetés nézet görbéi: a mért mindig, a minimál és a többlet a beállítás szerint. */
export function curvesFor(view: "phase" | "group_delay", p: ViewParams): PhaseCurve[] {
  const min = view === "phase" ? p.phaseMin : p.gdMin;
  const excess = view === "phase" ? p.phaseExcess : p.gdExcess;
  return ["measured", ...(min ? (["min"] as const) : []), ...(excess ? (["excess"] as const) : [])];
}

export function optionsFor(view: MeasureViewId, p: ViewParams): AnalysisOptions {
  if (view === "fdw") return { cycles: p.cycles };
  if (view === "phase" || view === "group_delay") return { windowMs: p.windowMs };
  if (view === "csd") return p.csd ?? { band: DECAY_BANDS.full };
  if (view === "spectrogram") return p.spec ?? { band: DECAY_BANDS.full };
  return {};
}

/**
 * A nézet elemzési kérései: a többpontos nézeteknél minden látható, IR-rel rendelkező pont, az egypontosaknál a
 * kijelölt (ha annak nincs IR-je, az első IR-es). A Frekvenciamenetnek nincs kérése. A kulcs a tároló
 * `analysisKey`-e, így egy eredményt csak egyszer kér a felület (gyorsítótár). A „Zaj vagy zengés” nézet két elemzésből
 * áll: a lista mindig, a kép csak ha a motor tudja (`caps`). A Spektrogram és a Vízesés előbb a képet kéri, utána a feliratokhoz a listát.
 */
export function viewRequests(
  view: MeasureViewId,
  points: readonly MeasurementPointSummary[],
  visibleIds: ReadonlySet<number>,
  selectedId: number | null,
  p: ViewParams,
  caps: readonly string[] = []
): ViewRequest[] {
  if (view === "response" || view === "excess_common") return [];
  const withIr = points.map((pt, index) => ({ pt, index })).filter((x) => x.pt.has_ir);
  const targets = MULTI_POINT[view]
    ? withIr.filter((x) => visibleIds.has(x.pt.id))
    : [withIr.find((x) => x.pt.id === selectedId) ?? withIr[0]].filter((x): x is { pt: MeasurementPointSummary; index: number } => !!x);
  const opts = optionsFor(view, p);
  const out: ViewRequest[] = [];
  for (const { pt, index } of targets) {
    if (view === "phase" || view === "group_delay") {
      for (const curve of curvesFor(view, p)) {
        const kind = kindForCurve(view, curve);
        out.push({ pointId: pt.id, index, kind, curve, key: analysisKey(pt.id, p.channel, kind, p.bands, opts) });
      }
    } else if (view === "noise" || view === "spectrogram") {
      const list: AnalysisKind[] = caps.includes(ROOM_RESONANCES_CAP) ? ["resonances"] : [];
      const image: AnalysisKind[] = caps.includes(ROOM_SPECTROGRAM_CAP) ? ["spectrogram"] : [];
      for (const kind of view === "noise" ? [...list, ...image] : [...image, ...list])
        out.push({ pointId: pt.id, index, kind, key: analysisKey(pt.id, p.channel, kind, p.bands, opts) });
    } else {
      const kind: AnalysisKind = view;
      out.push({ pointId: pt.id, index, kind, key: analysisKey(pt.id, p.channel, kind, p.bands, opts) });
      if (view === "csd" && caps.includes(ROOM_RESONANCES_CAP))
        out.push({ pointId: pt.id, index, kind: "resonances", key: analysisKey(pt.id, p.channel, "resonances", p.bands, opts) });
    }
  }
  return out;
}

/** A csatornák, amelyekhez IR van (a mérés csatornája szerint). */
export function channelsFor(resultChannel: string | undefined): MeasurementIrChannel[] {
  if (resultChannel === "left") return ["left"];
  if (resultChannel === "right") return ["right"];
  return ["left", "right"];
}

/** Óra:perc a „frissítve” felirathoz. */
export function clockText(at: number | null | undefined): string | null {
  if (!at) return null;
  const d = new Date(at);
  return `${String(d.getHours()).padStart(2, "0")}:${String(d.getMinutes()).padStart(2, "0")}`;
}
