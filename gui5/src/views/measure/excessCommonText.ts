import { formatFreq } from "@/components/chart/chartModel";
import {
  coherenceThreshold,
  EXCESS_CONST,
  type ExcessBandRow,
  type ExcessClassification,
  type ExcessPointClass,
  type ExcessState,
  type ExcessThresholds,
} from "@/dsp/excessCommon";
import type { AnalysisExcessCommonResult } from "@/ws/protocol";
import type { T } from "@/views/measure/useMeasureModel";

/**
 * B2b: a Közös fázis nézet feliratai a levezetésből (`classifyExcessCommon`, `excessBandList`). Csak azt mondja ki,
 * ami a motor mezőiből biztosan következik (terv 4.2). A `loo_fail_ids` felirata „a N. pont nélkül nem áll meg”,
 * ahol N a pontlista sorszáma, nem az azonosító; „hibás pont” szöveg nincs (terv 7.2).
 */

/** Szám a nyelv tizedesjelével, előjel nélkül („0,90”, „0.90”). */
export function fmtNum(v: number, digits: number, lang: string): string {
  return new Intl.NumberFormat(lang || "en", {
    minimumFractionDigits: digits,
    maximumFractionDigits: digits,
    useGrouping: false,
  })
    .format(v)
    .replace("-", "−");
}

/** Hz egészre kerekítve („84 Hz”); 1 kHz fölött a közös kurzorformátum („1,25 kHz”). */
export function fmtHz(hz: number, lang: string): string {
  return hz >= 1000 ? formatFreq(hz, lang) : `${Math.round(hz)} Hz`;
}

/** Magyar névelő a sorszám elé: „az 1.”, „az 5.”, „a 2.” (a kiejtés szerint; 1–99). */
export function huArticle(n: number): "a" | "az" {
  const s = String(n);
  return n === 1 || (s.startsWith("5") && s.length <= 2) ? "az" : "a";
}

/** Sorszámlista: „1., 2. és 3.” / „1, 2 and 3”. */
export function numberList(nos: readonly number[], t: T): string {
  const items = nos.map((n) => t("phase.common.no", { n }));
  if (items.length <= 1) return items.join("");
  return t("phase.common.listAnd", { head: items.slice(0, -1).join(", "), last: items[items.length - 1]! });
}

/** „az 1. és 2. pont nélkül nem áll meg” (a sorszámok a pontlistából). Ismeretlen sorszámnál `null`. */
export function withoutText(nos: ReadonlyArray<number | null>, t: T): string | null {
  if (nos.length === 0 || nos.some((n) => n === null || n <= 0)) return null;
  const list = nos as number[];
  // A magyar névelő a sorszám kiejtésétől függ („az 1.”, „a 2.”); más nyelven a két kulcs szövege azonos
  const key = huArticle(list[0]!) === "az" ? "phase.common.why.withoutAz" : "phase.common.why.withoutA";
  return t(key, { list: numberList(list, t) });
}

/** A sávcsík rövid felirata (állapot, illetve a nem javíthatónál az ok rövid neve). */
export function stripLabel(state: ExcessState | "mixed", code: string, t: T): string {
  if (state === "correctable") return t("phase.common.strip.correctable");
  if (state === "nothing") return t("phase.common.strip.nothing");
  if (state === "outside") return t("phase.common.strip.outside");
  if (state === "mixed") return t("phase.common.strip.mixed");
  return t(`phase.common.short.${code}`);
}

/** Az állapot neve („Javítható”, „Nincs mit javítani”, „Nem javítható”, „Nem vizsgált”). */
export function stateName(state: ExcessState | "mixed", t: T): string {
  return t(`phase.common.state.${state === "mixed" ? "not_correctable" : state}`);
}

export interface ReasonInput {
  code: ExcessPointClass["code"] | "mixed";
  state: ExcessState | "mixed";
  threshold?: number;
  which?: "r" | "gd" | "neighbors";
  withoutIds?: number[] | null;
  count?: number;
  /** Az r (a pontnál) vagy a szakasz legkisebb r-je. */
  r: number | null;
  /** A |késés| (ms) a pontnál, vagy a szakasz legnagyobbja. */
  gd: number | null;
}

/**
 * Az ok hosszú szövege (sávlista, buborék). `pointNos`: azonosítók → sorszámok a pontlistában. `atPoint`: a kurzor
 * egy rácspontját írjuk le („r 0,86 < 0,90”), nem egy szakaszt („legkisebb r 0,81, kell 0,90”).
 * A javíthatónál és a sávon kívülinél `null` (ott nincs ok).
 */
export function reasonText(
  x: ReasonInput,
  thr: ExcessThresholds,
  pointNos: (ids: readonly number[]) => Array<number | null>,
  t: T,
  lang: string,
  atPoint = false
): string | null {
  const r2 = (v: number) => fmtNum(v, 2, lang);
  switch (x.code) {
    case "correctable":
      return null;
    case "outside":
      return t("phase.common.why.outside");
    case "mixed":
      return t("phase.common.why.mixed", { n: x.count ?? 0 });
    case "no_data":
      return t("phase.common.why.no_data");
    case "weak_agreement": {
      const thrText = r2(x.threshold ?? thr.cohLo);
      if (x.r === null) return t("phase.common.short.weak_agreement");
      return atPoint
        ? t("phase.common.why.weakAt", { r: r2(x.r), thr: thrText })
        : t("phase.common.why.weak", { r: r2(x.r), thr: thrText });
    }
    case "below_gd":
      return t("phase.common.why.below_gd", { ms: fmtNum(thr.minGdMs, 1, lang) });
    case "at_threshold":
      if (x.which === "r")
        return t("phase.common.why.atR", { r: x.r === null ? "–" : r2(x.r), thr: r2(x.threshold ?? thr.cohLo) });
      if (x.which === "gd")
        return t("phase.common.why.atGd", { gd: x.gd === null ? "–" : r2(x.gd), ms: fmtNum(thr.minGdMs, 1, lang) });
      return t("phase.common.why.atNeighbors");
    case "too_narrow":
      return t("phase.common.why.too_narrow");
    case "dip":
      return t("phase.common.why.dip", { db: EXCESS_CONST.dipDepthDb });
    case "dip_narrowed":
      return t("phase.common.why.dip_narrowed");
    case "near_dip":
      return t("phase.common.why.near_dip");
    case "dip_or_loo":
      return t("phase.common.why.dip_or_loo");
    case "loo_dropped": {
      const w = x.withoutIds && x.withoutIds.length > 0 ? withoutText(pointNos(x.withoutIds), t) : null;
      return w ? t("phase.common.why.looWith", { without: w }) : t("phase.common.why.loo");
    }
    default:
      return null;
  }
}

/** A legközelebbi rácspont indexe (log-frekvencián); a rácson kívül `null`. */
export function nearestIndex(freq: readonly number[], x: number): number | null {
  const n = freq.length;
  if (n === 0 || !(x > 0) || x < freq[0]! / 1.01 || x > freq[n - 1]! * 1.01) return null;
  let lo = 0;
  let hi = n - 1;
  while (hi - lo > 1) {
    const mid = (lo + hi) >> 1;
    if (freq[mid]! < x) lo = mid;
    else hi = mid;
  }
  return Math.abs(Math.log(x / freq[lo]!)) <= Math.abs(Math.log(freq[hi]! / x)) ? lo : hi;
}

/**
 * A kurzor állapotsora (buborék utolsó sora, R20): „Gyenge egyezés: r 0,86 < 0,90”, „Javítható · r 0,97”.
 * Az r a pont egyezése; ha az ok már tartalmazza, nem ismétlődik.
 */
export function cursorStatusText(
  x: number,
  result: AnalysisExcessCommonResult,
  cls: ExcessClassification,
  pointNos: (ids: readonly number[]) => Array<number | null>,
  t: T,
  lang: string
): string | null {
  const j = nearestIndex(cls.freq, x);
  if (j === null) return null;
  const c = cls.points[j]!;
  const r = result.coherence[j];
  const gd = result.excess_gd_ms[j];
  const rv = typeof r === "number" && Number.isFinite(r) ? r : null;
  const gv = typeof gd === "number" && Number.isFinite(gd) ? Math.abs(gd) : null;
  const reason = reasonText({ ...c, r: rv, gd: gv }, cls.thresholds, pointNos, t, lang, true);
  const head = stateName(c.state, t);
  const withR =
    rv !== null && c.state !== "outside" && c.code !== "weak_agreement" && !(c.code === "at_threshold" && c.which === "r")
      ? ` · r ${fmtNum(rv, 2, lang)}`
      : "";
  return reason ? `${head}: ${reason}${withR}` : `${head}${withR}`;
}

/** A sávlista egy sorának tartománya: „50–84 Hz (0,75 okt.)”. */
export function rangeText(row: Pick<ExcessBandRow, "loHz" | "hiHz" | "spanOct">, t: T, lang: string): string {
  return `${hzRange(row.loHz, row.hiHz, t, lang)} (${t("phase.common.bands.width", { oct: fmtNum(row.spanOct, 2, lang) })})`;
}

/** Tartomány: „50–84 Hz”; ha a felső vége 1 kHz fölött van: „800 Hz – 1,25 kHz”. */
export function hzRange(lo: number, hi: number, t: T, lang: string): string {
  return hi >= 1000
    ? `${fmtHz(lo, lang)} – ${fmtHz(hi, lang)}`
    : t("phase.common.bands.range", { lo: Math.round(lo), hi: Math.round(hi) });
}

/** A küszöb felirata: „küszöb 0,90 / 0,95” (500 Hz-ig, illetve fölötte). */
export function thresholdLabel(thr: ExcessThresholds, t: T, lang: string): string {
  return t("phase.common.thresholdLabel", { lo: fmtNum(thr.cohLo, 2, lang), hi: fmtNum(thr.cohHi, 2, lang) });
}

/** A küszöb a frekvencián (a lépcsős küszöbvonalhoz). */
export function thresholdAt(f: number, thr: ExcessThresholds): number {
  return coherenceThreshold(f, thr);
}
