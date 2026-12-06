/**
 * Szobakorrekció kliens-oldali segédszámítások (kizárólag megjelenítéshez és preamp-számításhoz;
 * a korrekciós sávokat mindig a motor számítja!).
 * Forrás: gui_integrated_system.html L20967–21020.
 */
import { compileBands, evalCompiledAt } from "@/dsp/eqMath";
import type { RoomEqMode } from "@/store/toolsStore";
import type { EqBandPayload, MeasurementBand, MeasurementResultMessage } from "@/ws/protocol";

export function measurementBandToEqPayload(b: MeasurementBand): EqBandPayload {
  return {
    type: b.type,
    mode: 6, // APO DR
    slope: 0,
    freq: b.freq,
    gain: b.gainDb,
    q: b.q,
    width: 4.0,
  };
}

export function evalMeasurementBandsDb(
  bands: readonly MeasurementBand[] | undefined,
  freqs: readonly number[],
  sr = 48000
): number[] {
  if (!bands || bands.length === 0) return freqs.map(() => 0);
  const compiled = compileBands(bands.map(measurementBandToEqPayload), sr);
  return freqs.map((f) => evalCompiledAt(compiled, f, sr).magDb);
}

function peakPositiveDb(bands: readonly MeasurementBand[] | undefined, sr = 48000): number {
  if (!bands || bands.length === 0) return 0;
  const compiled = compileBands(bands.map(measurementBandToEqPayload), sr);
  const lo = Math.log10(20);
  const hi = Math.log10(20000);
  let pk = 0;
  for (let i = 0; i <= 300; i++) {
    const f = Math.pow(10, lo + ((hi - lo) * i) / 300);
    const d = evalCompiledAt(compiled, f, sr).magDb;
    if (d > pk) pk = d;
  }
  return pk;
}

/**
 * Pontos 4.0 `computeRwPreampDb` képlet (gui_integrated_system.html L20967–20981):
 * - Ha nincs 0,05 dB feletti kiemelés (csak vágás): 0.0 dB
 * - Különben: max(-36.0, round(-(maxPosEq + |min(0, headroomDb)|) * 10) / 10)
 */
export function computeRoomPreampDb(
  res: MeasurementResultMessage | null,
  eqMode: RoomEqMode,
  headroomDb: number
): number {
  if (!res) return 0;
  const useSplit =
    res.channel === "both" &&
    eqMode === "split" &&
    Array.isArray(res.bands_left) &&
    Array.isArray(res.bands_right);
  const maxPosEq = useSplit
    ? Math.max(peakPositiveDb(res.bands_left), peakPositiveDb(res.bands_right))
    : peakPositiveDb(res.bands);

  if (maxPosEq <= 0.05) return 0.0;
  const margin = Math.abs(Math.min(0, headroomDb));
  return Math.max(-36.0, Math.round(-(maxPosEq + margin) * 10) / 10);
}

/**
 * A/B összehasonlítás középsávos hangerő-különbsége (200 Hz – 5 kHz, L20984–21020).
 */
export function computeRoomAbMidbandDeltaDb(
  res: MeasurementResultMessage | null,
  eqMode: RoomEqMode,
  preampDb: number
): number {
  if (!res) return 0;
  const useSplit =
    res.channel === "both" &&
    eqMode === "split" &&
    Array.isArray(res.bands_left) &&
    Array.isArray(res.bands_right);
  const cL = compileBands(
    (useSplit ? res.bands_left ?? [] : res.bands ?? []).map(measurementBandToEqPayload)
  );
  const cR = useSplit ? compileBands((res.bands_right ?? []).map(measurementBandToEqPayload)) : null;

  const lo = Math.log10(200);
  const hi = Math.log10(5000);
  const steps = 40;
  let sum = 0;
  for (let i = 0; i <= steps; i++) {
    const f = Math.pow(10, lo + ((hi - lo) * i) / steps);
    const dL = evalCompiledAt(cL, f).magDb;
    const d = cR ? (dL + evalCompiledAt(cR, f).magDb) / 2 : dL;
    sum += d;
  }
  return Math.round((sum / (steps + 1) + preampDb) * 10) / 10;
}
