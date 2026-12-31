/**
 * Az EQ-grafikon függőleges nézetének (±dB tartomány és közép) illesztése a görbéhez. Grafikontól független,
 * tiszta logika, a közös `freqAxis` tengelyre építve (J1 + J2).
 *
 * A grafikon leképezése (mindkét felületen): `y = midY - (db - center) / range * 0.45 * plotH`, vagyis a teljes
 * rajzmagasság `center ± range / 0.9` dB-t mutat.
 *
 * Forrás: a 4.x felület `fitEqDbView` függvénye (`gui_integrated_system.html`): a preamppal együtt rajzolt teljes
 * görbe és a látható sávpontok férjenek el, legalább 2 dB magas tartománnyal.
 */
import { bandHasGain, compileBands, evalDisplayPoint } from "@/dsp/eqMath";
import { DEFAULT_FREQ_RANGE, makeFreqAxis, type FreqAxis, type FreqRangeId } from "@/dsp/freqAxis";
import type { EqBandPayload, EqResponseMessage } from "@/ws/protocol";

export const EQ_DB_RANGE_MIN = 1;
export const EQ_DB_RANGE_MAX = 48;
export const EQ_DB_CENTER_LIMIT = 36;
export const EQ_ZOOM_MAX = 8;
/** A rajzterület alján és tetején ennyi rész (a teljes magasság arányában) marad szabadon a görbe körül. */
export const EQ_FIT_MARGIN = 0.05;

export interface EqDbView {
  range: number;
  center: number;
}

export interface EqChartRangeInput {
  eqFreqRange: FreqRangeId;
  /** A felhasználó ebben a munkamenetben maga választott tartományt. */
  eqFreqRangePicked: boolean;
  eqZoomX: number;
  eqDraggingBand: boolean;
  /** A nagyítás vagy a pöttyhúzás kezdetén látott tengely: közben nem válthat alattuk. */
  eqHeldAxis: FreqRangeId | null;
  bands: readonly EqBandPayload[];
  bandsR: readonly EqBandPayload[];
  eqSplit: boolean;
}

/**
 * Az EQ-grafikon tényleges tengelye. Fejhallgató-mérés mellett az alapértelmezett 1 Hz–24 kHz helyett 20 Hz-től indul
 * (a mérés is onnan van), kivéve, ha van 20 Hz alatti bekapcsolt sáv.
 */
export function eqChartRange(s: EqChartRangeInput, headphoneShown: boolean): FreqRangeId {
  if ((s.eqZoomX > 1.001 || s.eqDraggingBand) && s.eqHeldAxis) return s.eqHeldAxis;
  if (!headphoneShown || s.eqFreqRangePicked || s.eqFreqRange !== DEFAULT_FREQ_RANGE) return s.eqFreqRange;
  const low = (b: EqBandPayload) => b.type !== 0 && b.freq < 20;
  return s.bands.some(low) || (s.eqSplit && s.bandsR.some(low)) ? s.eqFreqRange : "20-20k";
}

/** A látható normalizált tengelytartomány (u ∈ [0, 1]) a vízszintes nagyításból és eltolásból. */
export function visibleUBounds(
  zoomX: number,
  panCenterU: number
): { uMin: number; uMax: number; visSpan: number; centerU: number } {
  const z = Math.max(1, Math.min(EQ_ZOOM_MAX, Number.isFinite(zoomX) ? zoomX : 1));
  const visSpan = 1 / z;
  const half = visSpan / 2;
  const rawCenter = Number.isFinite(panCenterU) ? panCenterU : 0.5;
  const centerU = Math.min(1 - half, Math.max(half, rawCenter));
  return { uMin: centerU - half, uMax: centerU + half, visSpan, centerU };
}

export interface EqCurveExtentInput {
  /** A szerkesztett (rajzolt) csatorna sávjai; ezek pontjai is látszanak. */
  activeBands: readonly EqBandPayload[];
  /** Külön bal/jobb módban a másik csatorna sávjai (szaggatott görbe), különben null. */
  otherBands: readonly EqBandPayload[] | null;
  preamp: number;
  /** Frekvenciatengely (J2: 1 Hz–24 kHz log, 20 Hz–20 kHz log vagy 0–24 kHz hajlított). */
  axis?: FreqAxis;
  /** Látható normalizált tengelyhatárok u ∈ [0, 1] (`visibleUBounds` kimenete). */
  uMin: number;
  uMax: number;
  /** Rajzolják-e a görbét (a „Görbe” kapcsoló); ha nem, csak a sávpontok számítanak. */
  showCurve?: boolean;
  sr?: number;
  points?: number;
  /** Ha van motor `eq_response` válasz, az élő úton futó módhoz ezt használjuk a helyi IIR helyett. */
  eqResponse?: EqResponseMessage | null;
  activeChannel?: "L" | "R";
  runMode?: number;
}

/** A látható görbe(k) (preamppal, Nyquist-határig) és a látható sávpontok legkisebb és legnagyobb dB-értéke. */
export function eqCurveExtent(input: EqCurveExtentInput): { lo: number; hi: number } {
  const sr = input.sr ?? 48000;
  const nyquist = sr / 2;
  const axis = input.axis ?? makeFreqAxis();
  const n = Math.max(16, input.points ?? 300);
  const uMin = Math.max(0, Math.min(1, input.uMin));
  const uMax = Math.max(uMin, Math.min(1, input.uMax));
  const activeCh = input.activeChannel ?? "L";
  const otherCh: "L" | "R" = activeCh === "R" ? "L" : "R";
  const resp = input.eqResponse ?? null;
  const runMode = input.runMode ?? 0;

  let lo = Infinity;
  let hi = -Infinity;

  if (input.showCurve !== false) {
    const entries: Array<{ comp: ReturnType<typeof compileBands>; ch: "L" | "R" }> = [
      { comp: compileBands(input.activeBands, sr), ch: activeCh },
    ];
    if (input.otherBands) {
      entries.push({ comp: compileBands(input.otherBands, sr), ch: otherCh });
    }
    for (const { comp, ch } of entries) {
      for (let i = 0; i <= n; i++) {
        const u = uMin + ((uMax - uMin) * i) / n;
        const f = axis.toF(u);
        if (f > nyquist) continue;
        // 0 Hz-en a biquad/válasz DC-értékét egy kis pozitív frekvencián közelítjük, hogy ne legyen log(0)
        const fEval = f <= 0 ? 0.5 : f;
        const magDb =
          comp.length > 0 ? evalDisplayPoint(resp, comp, fEval, sr, ch, runMode).magDb : 0;
        const v = magDb + input.preamp;
        if (Number.isFinite(v)) {
          if (v < lo) lo = v;
          if (v > hi) hi = v;
        }
      }
    }
  }

  const fMin = axis.toF(uMin);
  const fMax = axis.toF(uMax);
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

/**
 * Kilóg-e a [lo, hi] görbe/sáv tartomány az aktuális nézetből (4.x önjavítás és `data-attn` jelzés).
 * A nézet teljes látható magassága `dbCenter ± dbRange / 0.9`; enyhe küszöbbel (0,05 dB) elkerüli a kerekítési remegést.
 */
export function isCurveOutOfView(lo: number, hi: number, dbRange: number, dbCenter: number): boolean {
  if (!Number.isFinite(lo) || !Number.isFinite(hi)) return false;
  const halfVis = Math.max(EQ_DB_RANGE_MIN, dbRange) / 0.9;
  const eps = 0.05;
  return hi > dbCenter + halfVis + eps || lo < dbCenter - halfVis - eps;
}
