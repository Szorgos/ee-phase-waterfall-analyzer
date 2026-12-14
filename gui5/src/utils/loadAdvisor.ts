import type {
  LoadAdvisorPhase,
  LoadAdvisorReserve,
  LoadAdvisorState,
  LoadAdvisorStep,
  LoadAdvisorWhere,
} from "@/ws/protocol";

export type TranslateFn = (key: string, vars?: Record<string, string | number>) => string;

export type ReserveChannel = "decoder" | "bridge" | "dsp";

export interface ReserveHistory {
  decoder: number[];
  bridge: number[];
  dsp: number[];
  /** Addig mért szál, amelynek a tartaléka figyelés vagy túlterhelés közben eltűnt („nincs adat”). */
  noData: Record<ReserveChannel, boolean>;
}

export const EMPTY_RESERVE_HISTORY: ReserveHistory = {
  decoder: [],
  bridge: [],
  dsp: [],
  noData: { decoder: false, bridge: false, dsp: false },
};

/** Az utolsó ennyi mintából számolunk mediánt (A6: a decoder tartalék simítatlan a motorból). */
export const RESERVE_MEDIAN_WINDOW = 5;

/** A sáv legalább ennyi ideig látszik, hogy átmeneti ingadozáskor ne villogjon (terv 4.1). */
export const BANNER_MIN_DISPLAY_MS = 20_000;

export function isLoadAdvisorV2(la?: LoadAdvisorState | null): boolean {
  return typeof la?.v === "number" && la.v >= 2;
}

function clamp01(v: number): number {
  return Math.max(0, Math.min(1, v));
}

/**
 * Frissíti a csatornánkénti görgetett ablakot az új `reserve` pillanatképpel.
 * `phase`: a v2 tanácsadó fázisa (a v1-nél nincs). `watch` / `overload` alatt az eltűnt, addig mért szál
 * „nincs adat” lesz, és az is marad, amíg újra nem jön érték vagy a fázis meg nem változik.
 */
export function pushReserveSample(
  prev: ReserveHistory,
  raw?: LoadAdvisorReserve | null,
  phase?: LoadAdvisorPhase,
): ReserveHistory {
  const troubled = phase === "watch" || phase === "overload";
  const nextChannel = (ch: ReserveChannel): number[] => {
    const val = raw?.[ch];
    if (typeof val !== "number" || !Number.isFinite(val)) return [];
    const merged = [...prev[ch], clamp01(val)];
    return merged.length > RESERVE_MEDIAN_WINDOW
      ? merged.slice(merged.length - RESERVE_MEDIAN_WINDOW)
      : merged;
  };
  const next: ReserveHistory = {
    decoder: nextChannel("decoder"),
    bridge: nextChannel("bridge"),
    dsp: nextChannel("dsp"),
    noData: { ...EMPTY_RESERVE_HISTORY.noData },
  };
  for (const ch of ["decoder", "bridge", "dsp"] as const) {
    next.noData[ch] = troubled && next[ch].length === 0 && (prev[ch].length > 0 || prev.noData[ch]);
  }
  return next;
}

/** Medián tetszőleges véges számlistából; üres listára `null`. */
export function medianValue(samples: readonly number[]): number | null {
  const valid = samples.filter((v) => Number.isFinite(v));
  if (valid.length === 0) return null;
  const sorted = [...valid].sort((a, b) => a - b);
  const mid = Math.floor(sorted.length / 2);
  return sorted.length % 2 === 1
    ? sorted[mid]!
    : (sorted[mid - 1]! + sorted[mid]!) / 2;
}

/**
 * Simított (medián) tartalék csatornánként. Ha a görgetett ablak üres (pl. közvetlen állapotbeírás),
 * a nyers értéket adja vissza, így a kártya azonnal valós értéket mutat.
 */
export function computeSmoothedReserve(
  hist: ReserveHistory,
  raw?: LoadAdvisorReserve | null,
): LoadAdvisorReserve {
  const out: LoadAdvisorReserve = {};
  const channels = ["decoder", "bridge", "dsp"] as const;
  for (const ch of channels) {
    const med = medianValue(hist[ch]);
    if (med !== null) {
      out[ch] = med;
    } else if (typeof raw?.[ch] === "number" && Number.isFinite(raw[ch]!)) {
      out[ch] = clamp01(raw[ch]!);
    }
  }
  return out;
}

/**
 * A legszűkebb (legkisebb) tartalék a jelenleg dolgozó szálak közül; ha egyik sem aktív, `null`.
 * Ha bármelyik szál „nincs adat”, a legszűkebb tartalék ismeretlen, ezért szintén `null`.
 */
export function minReserve(res: LoadAdvisorReserve, noData?: ReserveHistory["noData"]): number | null {
  if (noData && (noData.decoder || noData.bridge || noData.dsp)) return null;
  const vals = [res.decoder, res.bridge, res.dsp].filter(
    (v): v is number => typeof v === "number" && Number.isFinite(v),
  );
  if (vals.length === 0) return null;
  return Math.min(...vals);
}

export function formatKhzLabel(hz: number): string {
  if (!Number.isFinite(hz) || hz <= 0) return "0 kHz";
  const k = hz / 1000;
  return `${k % 1 === 0 ? k.toFixed(0) : k.toFixed(1)} kHz`;
}

/** Helyi `HH:MM` időpont Unix másodpercből (`appliedAt`). */
export function formatAppliedTime(unixSec?: number): string | null {
  if (typeof unixSec !== "number" || !Number.isFinite(unixSec) || unixSec <= 0) {
    return null;
  }
  const d = new Date(unixSec * 1000);
  if (Number.isNaN(d.getTime())) return null;
  const hh = String(d.getHours()).padStart(2, "0");
  const mm = String(d.getMinutes()).padStart(2, "0");
  return `${hh}:${mm}`;
}

export function stepOptionKey(step: LoadAdvisorStep): string {
  return `${step.id}:${step.to === undefined ? "" : String(step.to)}`;
}

export function engineNameLabel(val: number | string | undefined, t: TranslateFn): string {
  const n = Number(val);
  if (n === 0) return t("ups.engineSoxr");
  if (n === 1) return t("ups.engineFft64");
  if (n === 2) return t("ups.engineFftDD");
  return String(val ?? "");
}

export function tierNameLabel(val: number | string | undefined, t: TranslateFn): string {
  switch (val) {
    case "low":
      return t("sq.tierLow");
    case "balanced":
      return t("sq.tierBalanced");
    case "best":
      return t("sq.tierBest");
    case "custom":
      return t("sq.badgeCustom");
    default:
      return String(val ?? "");
  }
}

/** Teljes lépésleírás a sávhoz és a „Más könnyítés…” ablakhoz. */
export function formatStepLabel(step: LoadAdvisorStep, t: TranslateFn): string {
  switch (step.id) {
    case "two_threads":
      return t("la2.step.two_threads");
    case "engine":
      return t("la2.step.engine", { to: engineNameLabel(step.to, t) });
    case "precision":
      return t("la2.step.precision", { to: String(step.to ?? 24) });
    case "max_rate":
      return t("la2.step.max_rate", { to: formatKhzLabel(Number(step.to ?? 0)) });
    case "live_off":
      return t("la2.step.live_off");
    case "tier":
      return t("la2.step.tier", { to: tierNameLabel(step.to, t) });
    case "upsample_off":
      return t("la2.step.upsample_off");
    case "preload":
      return t("la2.step.preload");
    default:
      return step.id;
  }
}

/** Rövid név az alkalmazott könnyítések sorához (pl. „192 kHz-es felső határ”). */
export function formatAppliedStepShort(step: LoadAdvisorStep, t: TranslateFn): string {
  switch (step.id) {
    case "two_threads":
      return t("la2.applied.two_threads");
    case "engine":
      return t("la2.applied.engine", { to: engineNameLabel(step.to, t) });
    case "precision":
      return t("la2.applied.precision", { to: String(step.to ?? 24) });
    case "max_rate":
      return t("la2.applied.max_rate", { to: formatKhzLabel(Number(step.to ?? 0)) });
    case "live_off":
      return t("la2.applied.live_off");
    case "tier":
      return t("la2.applied.tier", { to: tierNameLabel(step.to, t) });
    case "upsample_off":
      return t("la2.applied.upsample_off");
    case "preload":
      return t("la2.applied.preload");
    default:
      return step.id;
  }
}

export type LoadAdvisorImpactKey =
  | "none"
  | "inaudible"
  | "rate"
  | "audible"
  | "dspEnables";

/**
 * A lépés hatáscímkéi (terv 3.2 és 5.1):
 * - A „Bekapcsol a hangzás-lánc” a `from > 384000 && to <= 384000` feltételből és az aktív modulokból adódik.
 * - A `two_threads` ARM/Pi-n (`threshold <= 20`) óvatosabb címkét kap (terv 9.7 / 3.).
 */
export function stepImpactKeys(
  step: LoadAdvisorStep,
  opts: { hasActiveDsp: boolean; lowThresholdPi?: boolean },
): LoadAdvisorImpactKey[] {
  switch (step.id) {
    case "two_threads":
      return opts.lowThresholdPi ? ["inaudible"] : ["none"];
    case "engine":
    case "precision":
      return ["inaudible"];
    case "max_rate": {
      const fromHz = Number(step.from ?? 0);
      const toHz = Number(step.to ?? 0);
      if (fromHz > 384000 && toHz > 0 && toHz <= 384000) {
        return opts.hasActiveDsp
          ? ["rate", "audible", "dspEnables"]
          : ["rate", "audible"];
      }
      return ["rate"];
    }
    case "live_off":
    case "upsample_off":
      return ["rate"];
    case "tier":
      return ["audible"];
    case "preload":
      return ["none"];
    default:
      return [];
  }
}

export type LoadAdvisorTargetKey =
  | "player"
  | "system"
  | "playerAndSystem"
  | "dsp"
  | "all";

/** Melyik részt könnyíti a lépés (lejátszó / rendszerhang / hangzás-lánc; terv 3.2, 4.2). */
export function stepTargetKey(
  step: LoadAdvisorStep,
  where?: LoadAdvisorWhere,
): LoadAdvisorTargetKey {
  switch (step.id) {
    case "live_off":
      return "system";
    case "tier":
      return "dsp";
    case "preload":
      return "player";
    case "max_rate":
      return where === "dsp" ? "all" : "playerAndSystem";
    case "upsample_off":
      return where === "bridge" || where === "mixed" ? "playerAndSystem" : "player";
    case "two_threads":
    case "engine":
    case "precision":
      if (where === "bridge") return "system";
      if (where === "decoder") return "player";
      return "playerAndSystem";
    default:
      return "player";
  }
}

/** Igaz, ha a v2 állapotból jelenleg tájékoztató vagy javaslat sáv jár (nem ok/snoozed/sima watch). */
export function isV2SuggestionOrInfo(la?: LoadAdvisorState | null): boolean {
  if (!isLoadAdvisorV2(la) || !la) return false;
  if (la.phase === "overload") return true;
  if (
    la.phase === "watch" &&
    la.sustained === true &&
    (la.where === "system" || la.where === "io")
  ) {
    return true;
  }
  return false;
}
