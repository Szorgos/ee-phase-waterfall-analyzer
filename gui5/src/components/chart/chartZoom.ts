// A közös mérési grafikon (MeasureChart) nagyítási és eltolási logikája (J3).
// Tiszta, DOM-mentes segédfüggvények: logaritmikus frekvencia- és lineáris idő-/y-tengelyen a kurzor alatti
// érték helyben marad, a határok (1× .. 64× és a teljes tartomány) szigorúan tartanak.

import { freqTickLabel, freqTicks, niceTicks, tickLabel, type XAxisKind } from "@/components/chart/chartModel";

/** Legnagyobb megengedett nagyítás (X és Y tengelyen egyaránt). */
export const CHART_ZOOM_MAX = 64;
/** Egy görgőlépés nagyítási aránya (az EQ-grafikonnal azonos). */
export const CHART_ZOOM_FACTOR = 1.2;
/** Egy Shift+görgő lépés vízszintes eltolása a látható sáv arányában (az EQ-grafikonnal azonos). */
export const CHART_PAN_STEP = 0.08;

/** Egy grafikon nagyítási állapota; `null` = teljes tartomány az adott tengelyen. */
export interface ChartZoomState {
  x: [number, number] | null;
  y: [number, number] | null;
  /** Külön időtengely (ms) a spektrogramon és a vízesésen. */
  t?: [number, number] | null;
  /** Az alapnál szélesebbre állított teljes tartomány (`chartRange.ts`); a görgő ezen belül nagyít. */
  fullX?: [number, number];
  fullY?: [number, number];
  /** A „Tartomány” ablakban beállított állapot: a böngésző tárában is megmarad. */
  keep?: boolean;
}

export const EMPTY_CHART_ZOOM: ChartZoomState = { x: null, y: null };

const FULL_EPS = 1e-6;

function clamp(v: number, lo: number, hi: number): number {
  return Math.max(lo, Math.min(hi, v));
}

function toSpace(v: number, log: boolean): number {
  return log ? Math.log10(v) : v;
}

function fromSpace(u: number, log: boolean): number {
  return log ? Math.pow(10, u) : u;
}

function validBounds(bounds: [number, number], log: boolean): boolean {
  const [lo, hi] = bounds;
  if (!Number.isFinite(lo) || !Number.isFinite(hi) || !(hi > lo)) return false;
  if (log && !(lo > 0)) return false;
  return true;
}

/**
 * A mentett nagyítási tartományt a teljes adattartományba szorítja (pl. új mérés vagy rövidebb IR esetén).
 * Ha a szorított tartomány lefedi a teljes tartományt vagy nem esik egybe vele, `null`-t (teljes nézetet) ad.
 */
export function clampRangeToBounds(
  full: [number, number],
  current: [number, number] | null | undefined,
  log: boolean
): [number, number] | null {
  if (!current || !validBounds(full, log) || !validBounds(current, log)) return null;
  const f0 = toSpace(full[0], log);
  const f1 = toSpace(full[1], log);
  const fullSpan = f1 - f0;
  let c0 = clamp(toSpace(current[0], log), f0, f1);
  let c1 = clamp(toSpace(current[1], log), f0, f1);
  if (!(c1 > c0)) return null;

  const minSpan = fullSpan / CHART_ZOOM_MAX;
  let span = c1 - c0;
  if (span >= fullSpan * (1 - FULL_EPS)) return null;
  if (span < minSpan) {
    const mid = (c0 + c1) / 2;
    span = minSpan;
    c0 = clamp(mid - span / 2, f0, f1 - span);
    c1 = c0 + span;
  }
  // A nem szorított határ pontosan a megadott szám marad (a log10 oda-vissza 200 helyett 200,00000000000003-at adna)
  const exact = (u: number) => [...current, ...full].find((v) => toSpace(v, log) === u) ?? fromSpace(u, log);
  return [exact(c0), exact(c1)];
}

/**
 * Nagyítás egy tartományon a kurzor (`anchorFrac` ∈ [0, 1]) körül.
 * `factor > 1`: nagyítás (szűkebb sáv); `factor < 1`: kicsinyítés (szélesebb sáv).
 * A kurzor alatti érték helyben marad; ha eléri a teljes tartományt, `null`-t ad vissza.
 */
function zoomAxisRange(
  full: [number, number],
  current: [number, number] | null | undefined,
  anchorFrac: number,
  factor: number,
  log: boolean
): [number, number] | null {
  if (!validBounds(full, log) || !Number.isFinite(factor) || !(factor > 0)) {
    return clampRangeToBounds(full, current, log);
  }
  const f0 = toSpace(full[0], log);
  const f1 = toSpace(full[1], log);
  const fullSpan = f1 - f0;
  const clamped = clampRangeToBounds(full, current, log);
  const c0 = clamped ? toSpace(clamped[0], log) : f0;
  const c1 = clamped ? toSpace(clamped[1], log) : f1;
  const curSpan = c1 - c0;

  const frac = clamp(Number.isFinite(anchorFrac) ? anchorFrac : 0.5, 0, 1);
  const anchorU = c0 + frac * curSpan;
  const rawSpan = curSpan / factor;
  if (rawSpan >= fullSpan * (1 - FULL_EPS)) return null;

  const minSpan = fullSpan / CHART_ZOOM_MAX;
  const nextSpan = clamp(rawSpan, minSpan, fullSpan);
  let next0 = anchorU - frac * nextSpan;
  let next1 = next0 + nextSpan;
  if (next0 < f0) {
    next0 = f0;
    next1 = f0 + nextSpan;
  }
  if (next1 > f1) {
    next1 = f1;
    next0 = f1 - nextSpan;
  }
  next0 = Math.max(f0, next0);
  next1 = Math.min(f1, next1);
  if (next1 - next0 >= fullSpan * (1 - FULL_EPS)) return null;
  return [fromSpace(next0, log), fromSpace(next1, log)];
}

/** Vízszintes (X) nagyítás a kurzor körül (log-frekvencián log-térben, időtengelyen lineárisan). */
export function zoomXRange(
  full: [number, number],
  current: [number, number] | null | undefined,
  anchorFrac: number,
  factor: number,
  axisKind: XAxisKind
): [number, number] | null {
  return zoomAxisRange(full, current, anchorFrac, factor, axisKind === "logFreq");
}

/**
 * Vízszintes (X) eltolás a látható sáv arányában (`deltaFrac > 0`: jobbra, `< 0`: balra).
 * A teljes tartományon belül marad, a nagyítás mértékét nem változtatja.
 */
export function panXRange(
  full: [number, number],
  current: [number, number] | null | undefined,
  deltaFrac: number,
  axisKind: XAxisKind
): [number, number] | null {
  return panRange(full, current, deltaFrac, axisKind === "logFreq");
}

/**
 * Függőleges (Y) eltolás a látható sáv arányában (`deltaFrac > 0`: a nézet felfelé, nagyobb értékek felé lép).
 * Csak nagyított Y-nál hat; a teljes tartományon belül marad.
 */
export function panYRange(
  full: [number, number],
  current: [number, number] | null | undefined,
  deltaFrac: number
): [number, number] | null {
  return panRange(full, current, deltaFrac, false);
}

/** Közös eltolás egy tengelyen (B3): a sáv szélessége nem változik, a teljes tartományon belül marad. */
function panRange(
  full: [number, number],
  current: [number, number] | null | undefined,
  deltaFrac: number,
  log: boolean
): [number, number] | null {
  const clamped = clampRangeToBounds(full, current, log);
  if (!clamped || !Number.isFinite(deltaFrac) || deltaFrac === 0) return clamped;
  const f0 = toSpace(full[0], log);
  const f1 = toSpace(full[1], log);
  const c0 = toSpace(clamped[0], log);
  const c1 = toSpace(clamped[1], log);
  const span = c1 - c0;
  const next0 = clamp(c0 + deltaFrac * span, f0, f1 - span);
  const next1 = next0 + span;
  return [fromSpace(next0, log), fromSpace(next1, log)];
}

/** Függőleges (Y) nagyítás a kurzor magasságánál (`anchorFracFromBottom`: 0 = alja, 1 = teteje). */
export function zoomYRange(
  full: [number, number],
  current: [number, number] | null | undefined,
  anchorFracFromBottom: number,
  factor: number
): [number, number] | null {
  return zoomAxisRange(full, current, anchorFracFromBottom, factor, false);
}

/** Mentett X/Y nagyítás szorítása az aktuális teljes tartományokra. */
export function resolveChartZoom(
  fullX: [number, number] | null,
  fullY: [number, number],
  saved: ChartZoomState | undefined,
  axisKind: XAxisKind
): { x: [number, number] | null; y: [number, number] | null; isZoomed: boolean } {
  const x = fullX ? clampRangeToBounds(fullX, saved?.x, axisKind === "logFreq") : null;
  const y = clampRangeToBounds(fullY, saved?.y, false);
  return { x, y, isZoomed: x !== null || y !== null };
}

/** Visszaállítás teljes nézetre. */
export function resetChartZoom(): ChartZoomState {
  return { x: null, y: null };
}

/**
 * Frekvenciatengely rácsvonalai nagyított tartományban is: ha a szabványos 10-20-50 sorból kevesebb mint 4 vonal
 * esik a látható sávba, 1-2-5 lépésközű osztást ad a látható frekvenciatartományra.
 */
export function freqTicksForView(lo: number, hi: number, zoomed: boolean): Array<{ value: number; label: string }> {
  const std = freqTicks(lo, hi);
  if (!zoomed || std.length >= 4) {
    return std.map((f) => ({ value: f, label: freqTickLabel(f) }));
  }
  const { ticks, step } = niceTicks(lo, hi, 6);
  return ticks
    .filter((f) => f > 0 && f >= lo * 0.999 && f <= hi * 1.001)
    .map((f) => {
      if (f >= 1000) {
        const k = f / 1000;
        const kStep = step / 1000;
        const raw = tickLabel(k, kStep);
        const clean = raw.includes(".") ? raw.replace(/\.?0+$/, "") : raw;
        return { value: f, label: `${clean}k` };
      }
      return { value: f, label: tickLabel(f, step) };
    });
}
