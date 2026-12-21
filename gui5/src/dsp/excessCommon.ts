/**
 * B2a: a közös többletfázis (`analysis_request` `kind: "excess_common"`) kérésének leírása és a válaszból levezetett
 * állapotok és okok (terv: `_eszkozok/terv-fazis-b2-2026-12-21.md`, 4. pont).
 *
 * Alapelv:
 * - A „javítható” állapotot KIZÁRÓLAG a motor `correctable` listája adja; a felület soha nem becsli.
 * - Az okot a felület vezeti le, és csak akkor mond konkrét okot, ha az a kapott mezőkből biztosan következik.
 *   Ha nem következik, összevont okot ad (pl. „völgy vagy egy pont kihagyása”), vagy azt, hogy a kerekített adatból nem
 *   dönthető el („a küszöbön”).
 * - A `loo_fail_ids` azokat a pontokat sorolja fel, amelyek KIHAGYÁSAKOR egy javítható sávrész eltűnt. Ez nem „a rossz
 *   pont”: a felirat csak ennyit mondhat: „a N. pont nélkül nem áll meg”, soha nem azt, hogy a pont hibás (7.2/1).
 * - A `dip_bands` a teljes 10 Hz – 20 kHz-es rácsra szól; a felület a vizsgált sávra vágja (7.2/2).
 *
 * A feliratok szövege (i18n) a B2c lépésben készül; ez a modul az okok kódját és a számokat adja.
 */
import type {
  AnalysisExcessCommonResult,
  ExcessCommonBand,
  MeasurementIrChannel,
  MeasurementPointSummary,
} from "@/ws/protocol";

/** A motor képessége (`state.caps`), amely nélkül az `excess_common` nem kérhető. */
export const EXCESS_COMMON_CAP = "room_phase_common";

/**
 * A motor állandóinak tükre (`include/room/excess_common.hpp`). Az állandó-egyezési teszt (`fazis-b2a.test.ts`) a C++
 * fejlécből olvassa ki és veti össze őket: ha a motor küszöbe változik, a teszt bukik, és a felirat nem hazudhat
 * csendben. B1b-vel a motor a használt küszöböket is küldi (`params`), és a levezetés azokat használja.
 */
export const EXCESS_CONST = {
  ppo: 96,
  fMinHz: 10,
  fMaxHz: 20000,
  defaultCycles: 6,
  minCycles: 1,
  maxCycles: 200,
  // A motor alapértéke (kérés band_lo nélkül). A felület ennél lejjebb kér: EXCESS_REQUEST_BAND_LO_HZ.
  defaultBandLoHz: 50,
  defaultBandHiHz: 500,
  minBandLoHz: 20,
  maxBandHiHz: 5000,
  // 3 s-nál rövidebb mérőjelnél a motor az alsó határt legalább 30 Hz-re emeli (és a params.band_lo-ban visszaküldi)
  shortSweepSec: 3,
  shortSweepBandLoHz: 30,
  cohSplitHz: 500,
  cohLo: 0.9,
  cohHi: 0.95,
  dipSmoothOct: 1,
  dipDepthDb: 6,
  dipMaskHalfOct: 1 / 6,
  minGdMs: 0.2,
  minSpanOct: 1 / 3,
  delayFitLoHz: 2000,
  delayFitHiHz: 5000,
  minPoints: 3,
  // B1c: a kihagyásos próba lazább koherenciája, zajküszöbe és sávtűrése (a felület csak megjeleníti)
  looCohLo: 0.85,
  looCohHi: 0.92,
  looMinGdMs: 0.2,
  looMinKeep: 0.8,
  looMaxEdgeOct: 1 / 6,
} as const;

/**
 * A felület kérésének alsó határa (Hz). Tulajdonosi döntés 2026-12-21, álszobás próbával
 * (`_eszkozok/terv-kozos-fazis-30hz-2026-12-21.md`): 3 s-os és hosszabb sweepnél 20–30 Hz-en is kb. 1 ms-on belül.
 * A motor alapértéke (`defaultBandLoHz`, 50) ettől szándékosan eltér; a ténylegesen használt határ a válasz
 * `params.band_lo`-jában jön vissza (rövid sweepnél 30).
 */
export const EXCESS_REQUEST_BAND_LO_HZ = 20;

/** A választható felső határok (Hz); az 500 Hz fölöttiek kísérletiek (terv 6. pont). */
export const EXCESS_BAND_HI_CHOICES: readonly number[] = [500, 1000, 2000, 5000];

/** A kérés, ahogy a felület elküldi (terv 2.2). */
export interface ExcessCommonRequest {
  channel: MeasurementIrChannel;
  /** A számításba vett pontok, növekvő sorrendben */
  pointIds: number[];
  bandLoHz: number;
  bandHiHz: number;
  cycles: number;
}

/** A kérés a felület alapértékeivel (alsó határ 20 Hz, 6 ciklus; a felső határ a választott). */
export function excessCommonRequest(
  channel: MeasurementIrChannel,
  pointIds: readonly number[],
  bandHiHz: number = EXCESS_CONST.defaultBandHiHz
): ExcessCommonRequest {
  return {
    channel,
    pointIds: normPointIds(pointIds),
    bandLoHz: EXCESS_REQUEST_BAND_LO_HZ,
    bandHiHz,
    cycles: EXCESS_CONST.defaultCycles,
  };
}

/** Pozitív egész azonosítók, ismétlés nélkül, növekvő sorrendben. */
export function normPointIds(ids: readonly number[]): number[] {
  return [...new Set(ids.filter((id) => Number.isInteger(id) && id > 0))].sort((a, b) => a - b);
}

/** A tároló egy bejegyzése (`room.excessCommon[kulcs]`). */
export interface ExcessCommonEntry {
  /** A kérés azonosítója (`req`), amellyel a válasz és a hiba párosul */
  req: string;
  request: ExcessCommonRequest;
  status: "pending" | "ok" | "error";
  /** Számolás közben a korábbi eredmény megmarad (a felület halványítva mutatja) */
  result: AnalysisExcessCommonResult | null;
  /** A motor kódja (`NOT_ENOUGH_POINTS`, `BUSY`, `UNAUTHORIZED` …) vagy a felületé (`TIMEOUT`, `NOT_SENT`) */
  error: string | null;
  /** Az eredmény érkezésének ideje (ms) */
  at?: number;
}

/** A `requestExcessCommon` kimenete: elküldte, már megvan / függ, kevés a pont, vagy a motor nem tudja. */
export type ExcessCommonRequestOutcome = "sent" | "cached" | "too_few" | "no_cap" | "not_sent";

/** A gyorsítótár kulcsa: `excess:<csatorna>:<id-k>:lo<alsó>:hi<felső>:c<ciklus>` (terv 2.2). */
export function excessCommonKey(r: ExcessCommonRequest): string {
  return `excess:${r.channel}:${r.pointIds.join(",")}:lo${r.bandLoHz}:hi${r.bandHiHz}:c${r.cycles}`;
}

/**
 * A közös fázisba számító pontok (terv 2.1, 7. döntés): a pontlista látható, megtartott IR-es (`has_ir`) pontjai,
 * növekvő azonosító szerint. Csak a korrekció nélküli pontlistából (`room.points`) dolgozik: az ellenőrző pontok
 * (`verify_points`) nem számítanak bele, ahogy a motor `getPointIrs`-e sem veszi őket.
 */
export function excessCommonPointIds(
  points: readonly MeasurementPointSummary[],
  hidden: Readonly<Record<number, true | undefined>> = {}
): number[] {
  return normPointIds(points.filter((p) => p.has_ir === true && !hidden[p.id]).map((p) => p.id));
}

/** A pontok sorszáma a pontlistában (1-től), ahogy a felület a pontokat nevezi („N. pont”); ismeretlen id → null. */
export function pointNumbers(ids: readonly number[], points: readonly MeasurementPointSummary[]): Array<number | null> {
  return ids.map((id) => {
    const i = points.findIndex((p) => p.id === id);
    return i >= 0 ? i + 1 : null;
  });
}

/** A levezetéshez használt sáv és küszöbök: B1b-vel a motor `params`-ából, nélküle a kérésből és a tükrözött állandókból. */
export interface ExcessThresholds {
  bandLoHz: number;
  bandHiHz: number;
  cycles: number;
  cohLo: number;
  cohHi: number;
  cohSplitHz: number;
  minGdMs: number;
  minSpanOct: number;
  /** true: a motor küldte (`params`) */
  fromEngine: boolean;
}

const clamp = (v: number, lo: number, hi: number) => Math.min(hi, Math.max(lo, v));
const finite = (v: unknown): v is number => typeof v === "number" && Number.isFinite(v);

export function excessThresholds(
  result: AnalysisExcessCommonResult,
  request?: Pick<ExcessCommonRequest, "bandLoHz" | "bandHiHz" | "cycles"> | null
): ExcessThresholds {
  const p = result.params;
  if (
    p &&
    [p.band_lo, p.band_hi, p.cycles, p.coh_lo, p.coh_hi, p.coh_split_hz, p.min_gd_ms, p.min_span_oct].every(finite)
  ) {
    return {
      bandLoHz: p.band_lo,
      bandHiHz: p.band_hi,
      cycles: p.cycles,
      cohLo: p.coh_lo,
      cohHi: p.coh_hi,
      cohSplitHz: p.coh_split_hz,
      minGdMs: p.min_gd_ms,
      minSpanOct: p.min_span_oct,
      fromEngine: true,
    };
  }
  // A motor ugyanígy vág (ws_bridge.hpp, handleAnalysisRequest)
  const C = EXCESS_CONST;
  const lo = finite(request?.bandLoHz) ? request.bandLoHz : C.defaultBandLoHz;
  const hi = finite(request?.bandHiHz) ? request.bandHiHz : C.defaultBandHiHz;
  const cyc = finite(request?.cycles) ? request.cycles : C.defaultCycles;
  return {
    bandLoHz: clamp(lo, C.minBandLoHz, C.maxBandHiHz),
    bandHiHz: clamp(hi, C.minBandLoHz, C.maxBandHiHz),
    cycles: clamp(cyc, C.minCycles, C.maxCycles),
    cohLo: C.cohLo,
    cohHi: C.cohHi,
    cohSplitHz: C.cohSplitHz,
    minGdMs: C.minGdMs,
    minSpanOct: C.minSpanOct,
    fromEngine: false,
  };
}

/** Az egyezés küszöbe az adott frekvencián (≤ 500 Hz: 0,90, fölötte 0,95). */
export function coherenceThreshold(f: number, thr: Pick<ExcessThresholds, "cohLo" | "cohHi" | "cohSplitHz">): number {
  return f > thr.cohSplitHz ? thr.cohHi : thr.cohLo;
}

/** A sávszélek 2, a frekvenciák 3 tizedesre kerekítve jönnek; a rácslépés 10 Hz-en is ~0,07 Hz, így ez nem fog be szomszédot. */
const BAND_EPS_HZ = 0.006;
/** Az r és a késés 4 tizedesre kerekítve jön: ennyin belül a küszöbhöz képest nem dönthető el, melyik oldalon volt. */
const VALUE_EPS = 0.00005 + 1e-7;

function inBands(f: number, bands: readonly ExcessCommonBand[] | undefined): boolean {
  if (!bands) return false;
  for (const b of bands) if (f >= b[0] - BAND_EPS_HZ && f <= b[1] + BAND_EPS_HZ) return true;
  return false;
}

/** A `dip_bands` a vizsgált sávra vágva (7.2/2); a sávon kívüli völgy (pl. a mérőjel szélén) kimarad. */
export function dipBandsInBand(result: AnalysisExcessCommonResult, thr: ExcessThresholds): ExcessCommonBand[] {
  const out: ExcessCommonBand[] = [];
  for (const b of result.dip_bands ?? []) {
    const lo = Math.max(b[0], thr.bandLoHz);
    const hi = Math.min(b[1], thr.bandHiHz);
    if (hi >= lo) out.push([lo, hi]);
  }
  return out;
}

/** A sávcsík állapotai (terv 3.1/2): javítható · nincs mit javítani · nem javítható · nem vizsgált. */
export type ExcessState = "correctable" | "nothing" | "not_correctable" | "outside";

/**
 * Az ok kódja (terv 4.1). A felirat (B2c):
 * - `correctable`: javítható sáv (a kísérleti fázisjavítás szerint)
 * - `outside`: a vizsgált sávon kívül (K6)
 * - `no_data`: itt nincs érvényes mérési adat (K1; hogy miért, azt nem mondjuk ki)
 * - `weak_agreement`: a pontok itt nem egyeznek (r …, kell …) (K2)
 * - `below_gd`: a közös késés kisebb, mint 0,2 ms („nincs mit javítani”, K3)
 * - `at_threshold`: a küszöbön (a kerekített értékből nem dönthető el; `which`: melyik érték, vagy a szomszédoké)
 * - `too_narrow`: 1/3 oktávnál keskenyebb szakasz (K4)
 * - `dip`: völgy (B1b)
 * - `loo_dropped`: egy pont kihagyásakor eltűnt (B1b); `withoutIds`: „a N. pont nélkül nem áll meg” (csak ha a
 *   kihagyás egyetlen szakaszt érintett, különben null: akkor az összegzés mondja a pontokat)
 * - `dip_narrowed`: a völgy miatt túl keskeny (B1b)
 * - `near_dip`: völgy közelében (B1b nélkül, `loo_ok: true`)
 * - `dip_or_loo`: völgy vagy egy pont kihagyása (B1b nélkül, `loo_ok: false`; a kettő nem választható szét)
 */
export type ExcessReasonCode =
  | "correctable"
  | "outside"
  | "no_data"
  | "weak_agreement"
  | "below_gd"
  | "at_threshold"
  | "too_narrow"
  | "dip"
  | "loo_dropped"
  | "dip_narrowed"
  | "near_dip"
  | "dip_or_loo";

export interface ExcessPointClass {
  state: ExcessState;
  code: ExcessReasonCode;
  /** `weak_agreement` / `at_threshold` (r): a küszöb az adott frekvencián */
  threshold?: number;
  /** `at_threshold`: melyik érték van a küszöbön („neighbors”: a szakasz szélessége a szomszédok miatt bizonytalan) */
  which?: "r" | "gd" | "neighbors";
  /** `loo_dropped`: a pontok, amelyek nélkül ez a rész nem áll meg (null: több szakaszt érintett, nem tulajdonítható) */
  withoutIds?: number[] | null;
}

/** A levezetés eredménye rácspontonként, a használt küszöbökkel. */
export interface ExcessClassification {
  freq: number[];
  points: ExcessPointClass[];
  thresholds: ExcessThresholds;
  /** B1b-mezők megvannak (pontos okok) */
  hasB1b: boolean;
}

type Pass = "yes" | "no" | "unsure";

/**
 * Rácspontonkénti állapot és ok (terv 4.1). Sorrend (egyben elsőbbség):
 * K6 sávon kívül → motor `correctable` → K1 nincs adat → (B1b) kihagyáskor eltűnt → K2 gyenge egyezés → K3 kicsi késés →
 * K4 túl keskeny → K5 völgy / völgy miatt keskeny (B1b), illetve völgy közelében / völgy vagy kihagyás (B1b nélkül).
 */
export function classifyExcessCommon(
  result: AnalysisExcessCommonResult,
  request?: Pick<ExcessCommonRequest, "bandLoHz" | "bandHiHz" | "cycles"> | null
): ExcessClassification {
  const thr = excessThresholds(result, request);
  const freq = result.freq;
  const n = freq.length;
  const hasB1b =
    Array.isArray(result.dip_bands) && Array.isArray(result.raw_correctable) && Array.isArray(result.loo_fail_ids);
  const dips = hasB1b ? dipBandsInBand(result, thr) : [];

  const inBand = (j: number) => freq[j]! >= thr.bandLoHz && freq[j]! <= thr.bandHiHz;
  const isCorr = (j: number) => inBand(j) && inBands(freq[j]!, result.correctable);
  const isRaw = (j: number) => hasB1b && inBand(j) && inBands(freq[j]!, result.raw_correctable);

  // K1–K3 a dip nélkül: igen / nem / a küszöbön (kerekítés)
  const rPass: Pass[] = new Array(n);
  const gPass: Pass[] = new Array(n);
  for (let j = 0; j < n; j++) {
    const r = result.coherence[j];
    const gd = result.excess_gd_ms[j];
    if (!finite(r) || !finite(gd)) {
      rPass[j] = "no";
      gPass[j] = "no";
      continue;
    }
    const rt = coherenceThreshold(freq[j]!, thr);
    rPass[j] = Math.abs(r - rt) <= VALUE_EPS ? "unsure" : r >= rt ? "yes" : "no";
    const ag = Math.abs(gd);
    gPass[j] = Math.abs(ag - thr.minGdMs) <= VALUE_EPS ? "unsure" : ag >= thr.minGdMs ? "yes" : "no";
  }
  const pass = (j: number): Pass =>
    rPass[j] === "no" || gPass[j] === "no" ? "no" : rPass[j] === "unsure" || gPass[j] === "unsure" ? "unsure" : "yes";

  // A K1–K3-on (biztosan vagy talán) átmenő szakaszok szélessége a sávon belül: a motor a völgyet is kiveszi, így
  // a motor szakasza legfeljebb ekkora (felső becslés), illetve legalább a biztosan átmenőké (alsó becslés).
  const spanOk = (j: number, accept: (p: Pass) => boolean): boolean => {
    let a = j;
    let b = j;
    while (a - 1 >= 0 && inBand(a - 1) && accept(pass(a - 1))) a--;
    while (b + 1 < n && inBand(b + 1) && accept(pass(b + 1))) b++;
    return b > a && Math.log2(freq[b]! / freq[a]!) >= thr.minSpanOct - 1e-6;
  };

  // A kihagyáskor eltűnt szakaszok száma: ha csak egy van, a `loo_fail_ids` mind arra vonatkozik
  let droppedRuns = 0;
  for (let j = 0, prev = false; j < n; j++) {
    const d = isRaw(j) && !isCorr(j);
    if (d && !prev) droppedRuns++;
    prev = d;
  }
  const withoutIds = hasB1b && droppedRuns === 1 ? [...(result.loo_fail_ids ?? [])] : null;

  const points: ExcessPointClass[] = new Array(n);
  for (let j = 0; j < n; j++) {
    const f = freq[j]!;
    if (!inBand(j)) {
      points[j] = { state: "outside", code: "outside" };
      continue;
    }
    if (isCorr(j)) {
      points[j] = { state: "correctable", code: "correctable" };
      continue;
    }
    const r = result.coherence[j];
    const gd = result.excess_gd_ms[j];
    if (!finite(r) || !finite(gd)) {
      points[j] = { state: "not_correctable", code: "no_data" };
      continue;
    }
    // A motor szerint a teljes ponthalmazzal javítható volt, a kihagyásos próbán esett ki: ez biztos ok (B1b)
    if (isRaw(j)) {
      points[j] = { state: "not_correctable", code: "loo_dropped", withoutIds };
      continue;
    }
    const rt = coherenceThreshold(f, thr);
    if (rPass[j] === "no") {
      points[j] = { state: "not_correctable", code: "weak_agreement", threshold: rt };
      continue;
    }
    if (rPass[j] === "unsure") {
      points[j] = { state: "not_correctable", code: "at_threshold", which: "r", threshold: rt };
      continue;
    }
    if (gPass[j] === "no") {
      points[j] = { state: "nothing", code: "below_gd" };
      continue;
    }
    if (gPass[j] === "unsure") {
      points[j] = { state: "not_correctable", code: "at_threshold", which: "gd", threshold: thr.minGdMs };
      continue;
    }
    // K4: a K1–K3-on talán átmenő szakasz is keskeny → a motoré biztosan az (a völgy csak szűkíthet)
    if (!spanOk(j, (p) => p !== "no")) {
      points[j] = { state: "not_correctable", code: "too_narrow" };
      continue;
    }
    // A szakasz csak a kerekítés miatt bizonytalan pontokkal éri el az 1/3 oktávot: nem dönthető el
    if (!spanOk(j, (p) => p === "yes")) {
      points[j] = { state: "not_correctable", code: "at_threshold", which: "neighbors" };
      continue;
    }
    // K5: a pont és a szakasza a K1–K3-on átmegy, a motor mégsem tartotta meg
    if (hasB1b) {
      points[j] = inBands(f, dips)
        ? { state: "not_correctable", code: "dip" }
        : { state: "not_correctable", code: "dip_narrowed" };
    } else {
      points[j] = { state: "not_correctable", code: result.loo_ok ? "near_dip" : "dip_or_loo" };
    }
  }
  return { freq, points, thresholds: thr, hasB1b };
}

/** A sávlista egy sora (terv 3.4). */
export interface ExcessBandRow {
  loHz: number;
  hiHz: number;
  /** A szakasz szélessége oktávban (rácspontonként 1/96 oktávval számolva) */
  spanOct: number;
  /** `mixed`: 1/12 oktávnál keskenyebb, egymás melletti szakaszok összevonva („rövid szakaszok vegyes okkal (n)”) */
  state: ExcessState | "mixed";
  code: ExcessReasonCode | "mixed";
  /** `mixed`: hány rövid szakasz */
  count?: number;
  threshold?: number;
  which?: "r" | "gd" | "neighbors";
  withoutIds?: number[] | null;
  /** A szakasz legkisebb r-je (a feliratban: „legkisebb r 0,81, kell 0,90”) */
  minR: number | null;
  /** A szakasz legnagyobb |késése| (ms) */
  maxAbsGdMs: number | null;
}

export interface ExcessBandList {
  rows: ExcessBandRow[];
  /** A vizsgált sáv (a sávon kívüli rész egy „nem vizsgált” sorként jelenik meg: „50 Hz alatt, 500 Hz fölött”) */
  bandLoHz: number;
  bandHiHz: number;
}

const SHORT_OCT = 1 / 12;

function rowKey(c: ExcessPointClass): string {
  return [c.state, c.code, c.threshold ?? "", c.which ?? "", c.withoutIds ? c.withoutIds.join(",") : ""].join("|");
}

/**
 * A sávlista (terv 3.4): a vizsgált sáv egymás melletti, azonos állapotú és okú rácspontjai egy sort adnak; az 1/12
 * oktávnál keskenyebb, egymás melletti nem javítható szakaszok egy „vegyes” sorba kerülnek.
 */
export function excessBandList(result: AnalysisExcessCommonResult, cls: ExcessClassification): ExcessBandList {
  const { freq, points, thresholds: thr } = cls;
  const step = 1 / EXCESS_CONST.ppo;
  const raw: ExcessBandRow[] = [];
  let cur: { a: number; b: number; key: string } | null = null;
  const flush = () => {
    if (!cur) return;
    const c = points[cur.a]!;
    let minR: number | null = null;
    let maxGd: number | null = null;
    for (let j = cur.a; j <= cur.b; j++) {
      const r = result.coherence[j];
      const gd = result.excess_gd_ms[j];
      if (finite(r)) minR = minR === null ? r : Math.min(minR, r);
      if (finite(gd)) maxGd = maxGd === null ? Math.abs(gd) : Math.max(maxGd, Math.abs(gd));
    }
    raw.push({
      loHz: freq[cur.a]!,
      hiHz: freq[cur.b]!,
      spanOct: Math.log2(freq[cur.b]! / freq[cur.a]!) + step,
      state: c.state,
      code: c.code,
      ...(c.threshold !== undefined ? { threshold: c.threshold } : {}),
      ...(c.which !== undefined ? { which: c.which } : {}),
      ...(c.withoutIds !== undefined ? { withoutIds: c.withoutIds } : {}),
      minR,
      maxAbsGdMs: maxGd,
    });
    cur = null;
  };
  for (let j = 0; j < freq.length; j++) {
    const c = points[j]!;
    if (c.state === "outside") {
      flush();
      continue;
    }
    const key = rowKey(c);
    if (cur && cur.key === key && cur.b === j - 1) cur.b = j;
    else {
      flush();
      cur = { a: j, b: j, key };
    }
  }
  flush();

  // Rövid, nem javítható szakaszok összevonása (legalább kettő egymás mellett)
  const rows: ExcessBandRow[] = [];
  const isShort = (r: ExcessBandRow) => r.state !== "correctable" && r.spanOct < SHORT_OCT - 1e-9;
  for (let i = 0; i < raw.length; ) {
    let k = i;
    while (k < raw.length && isShort(raw[k]!)) k++;
    if (k - i >= 2) {
      const grp = raw.slice(i, k);
      const rs = grp.map((g) => g.minR).filter((v): v is number => v !== null);
      const gs = grp.map((g) => g.maxAbsGdMs).filter((v): v is number => v !== null);
      rows.push({
        loHz: grp[0]!.loHz,
        hiHz: grp[grp.length - 1]!.hiHz,
        spanOct: grp.reduce((s, g) => s + g.spanOct, 0),
        state: "mixed",
        code: "mixed",
        count: grp.length,
        minR: rs.length ? Math.min(...rs) : null,
        maxAbsGdMs: gs.length ? Math.max(...gs) : null,
      });
      i = k;
    } else {
      rows.push(raw[i]!);
      i++;
    }
  }
  return { rows, bandLoHz: thr.bandLoHz, bandHiHz: thr.bandHiHz };
}

/** Az összegzés (inspektor, export első sora; terv 3.3, B2c). */
export interface ExcessSummary {
  pointIds: number[];
  pointCount: number;
  /** 3 pontnál a kihagyásos próba szigorú: egy pont kihagyásakor csak 2 marad (Ó6) */
  strictLoo: boolean;
  /** A motor javítható sávjai (soha nem a felület becslése) */
  correctable: ExcessCommonBand[];
  looOk: boolean;
  /** B1b: a pontok, amelyek kihagyásakor egy javítható sávrész eltűnt (nélküle null: nem mondjuk ki) */
  looFailIds: number[] | null;
  thresholds: ExcessThresholds;
  hasB1b: boolean;
}

export function excessSummary(result: AnalysisExcessCommonResult, cls: ExcessClassification): ExcessSummary {
  const ids = Array.isArray(result.point_ids) ? [...result.point_ids] : [];
  return {
    pointIds: ids,
    pointCount: ids.length,
    strictLoo: ids.length === EXCESS_CONST.minPoints,
    correctable: (result.correctable ?? []).map((b) => [b[0], b[1]] as ExcessCommonBand),
    looOk: result.loo_ok === true,
    looFailIds: cls.hasB1b ? [...(result.loo_fail_ids ?? [])] : null,
    thresholds: cls.thresholds,
    hasB1b: cls.hasB1b,
  };
}
