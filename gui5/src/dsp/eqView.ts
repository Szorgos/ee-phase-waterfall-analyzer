/**
 * Az EQ-grafikon függőleges nézetének (±dB tartomány és közép) illesztése a görbéhez. Grafikontól független,
 * tiszta logika: a mostani `EqSpectrumCanvas` és a V3 Hangzás-grafikonja is ezt használja.
 *
 * A grafikon leképezése (mindkét felületen): `y = midY - (db - center) / range * 0.45 * plotH`, vagyis a teljes
 * rajzmagasság `center ± range / 0.9` dB-t mutat.
 *
 * Forrás: a 4.x felület `fitEqDbView` függvénye (`gui_integrated_system.html`): a preamppal együtt rajzolt teljes
 * görbe és a látható sávpontok férjenek el, legalább 2 dB magas tartománnyal.
 */
import { bandHasGain, compileBands, evalCompiledAt } from "@/dsp/eqMath";
import type { EqBandPayload } from "@/ws/protocol";

export const EQ_LOG_MIN = Math.log10(20);
export const EQ_LOG_MAX = Math.log10(20000);
export const EQ_DB_RANGE_MIN = 1;
export const EQ_DB_RANGE_MAX = 48;
export const EQ_DB_CENTER_LIMIT = 36;
/** A rajzterület alján és tetején ennyi rész (a teljes magasság arányában) marad szabadon a görbe körül. */
export const EQ_FIT_MARGIN = 0.05;

export interface EqDbView {
  range: number;
  center: number;
}

/** A látható frekvenciasáv (log10 Hz) a vízszintes nagyításból és eltolásból, ahogy a grafikon számolja. */
export function visibleLogBounds(zoomX: number, panCenterLog: number): { minLog: number; maxLog: number } {
  const span = (EQ_LOG_MAX - EQ_LOG_MIN) / Math.max(1, zoomX);
  const half = span / 2;
  const center = Math.min(EQ_LOG_MAX - half, Math.max(EQ_LOG_MIN + half, panCenterLog));
  return { minLog: center - half, maxLog: center + half };
}

export interface EqCurveExtentInput {
  /** A szerkesztett (rajzolt) csatorna sávjai; ezek pontjai is látszanak. */
  activeBands: readonly EqBandPayload[];
  /** Külön bal/jobb módban a másik csatorna sávjai (szaggatott görbe), különben null. */
  otherBands: readonly EqBandPayload[] | null;
  preamp: number;
  minLog: number;
  maxLog: number;
  /** Rajzolják-e a görbét (a „Görbe” kapcsoló); ha nem, csak a sávpontok számítanak. */
  showCurve?: boolean;
  sr?: number;
  points?: number;
}

/** A látható görbe(k) (preamppal) és a látható sávpontok legkisebb és legnagyobb dB-értéke. */
export function eqCurveExtent(input: EqCurveExtentInput): { lo: number; hi: number } {
  const sr = input.sr ?? 48000;
  const n = Math.max(16, input.points ?? 300);
  let lo = Infinity;
  let hi = -Infinity;
  if (input.showCurve !== false) {
    const curves = [compileBands(input.activeBands, sr)];
    if (input.otherBands) curves.push(compileBands(input.otherBands, sr));
    for (const comp of curves) {
      for (let i = 0; i <= n; i++) {
        const f = Math.pow(10, input.minLog + ((input.maxLog - input.minLog) * i) / n);
        const v = (comp.length > 0 ? evalCompiledAt(comp, f, sr).magDb : 0) + input.preamp;
        if (v < lo) lo = v;
        if (v > hi) hi = v;
      }
    }
  }
  const fMin = Math.pow(10, input.minLog);
  const fMax = Math.pow(10, input.maxLog);
  for (const b of input.activeBands) {
    if (b.type === 0 || b.freq < fMin || b.freq > fMax) continue;
    const v = bandHasGain(b.type) ? b.gain : 0;
    if (v < lo) lo = v;
    if (v > hi) hi = v;
  }
  if (!Number.isFinite(lo) || !Number.isFinite(hi)) return { lo: 0, hi: 0 };
  return { lo, hi };
}

/** ±dB tartomány és közép, amelyben a [lo, hi] sáv a margóval együtt elfér (0,1 dB-re felfelé kerekítve). */
export function fitDbView(lo: number, hi: number, margin = EQ_FIT_MARGIN): EqDbView {
  let a = Number.isFinite(lo) ? lo : 0;
  let b = Number.isFinite(hi) ? hi : 0;
  if (b < a) [a, b] = [b, a];
  if (b - a < 2) {
    const m = (a + b) / 2;
    a = m - 1;
    b = m + 1;
  }
  // A teljes magasság fele range / 0.9 dB; ebből a margó a két szélen 2 × margin rész
  const usable = Math.max(0.1, 1 - 2 * margin);
  const rawRange = (((b - a) / 2) * 0.9) / usable;
  const range = Math.min(EQ_DB_RANGE_MAX, Math.max(EQ_DB_RANGE_MIN, Math.ceil(rawRange * 10 - 1e-9) / 10));
  const rawCenter = Math.round(((a + b) / 2) * 100) / 100;
  const center = Math.min(EQ_DB_CENTER_LIMIT, Math.max(-EQ_DB_CENTER_LIMIT, rawCenter));
  return { range, center: Math.abs(center) < 0.005 ? 0 : center };
}
