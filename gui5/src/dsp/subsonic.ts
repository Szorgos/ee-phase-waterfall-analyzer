/**
 * S2c: a mélyvágás 1 Hz-es állítása és a mérés utáni javaslat (a felület oldala).
 *
 * - A motor `state.caps` „subsonic_1hz” képessége mellett a mélyvágás 10–60 Hz között egész Hz-re állítható. Régebbi
 *   motor csak a 10/15/…/35 értéket fogadja (a többit kikapcsolásnak veszi), ezért nála a régi választó marad.
 * - A javaslatot a motor számolja (`measurement_result.recommended_subsonic_hz`, 0 = nincs): a legnagyobb vágás,
 *   amely a hangfal mért alsó pontján legfeljebb 0,3 dB-t vesz el. A felület csak megjeleníti; magától nem állítja be.
 * - Az „Alkalmaz” előtti beállítás (pillanatkép) a böngésző tárolójában is megmarad, így a visszavonás újratöltés
 *   után is pontosan azt állítja vissza.
 */

import type { MeasurementResultMessage } from "@/ws/protocol";

export const SUBSONIC_1HZ_CAP = "subsonic_1hz";
export const SUBSONIC_MIN_HZ = 10;
export const SUBSONIC_MAX_HZ = 60;
/** Az 1 Hz-es mód kikapcsolt csúszkájának kezdőértéke bekapcsoláskor (a régi alapértelmezett vágás). */
export const SUBSONIC_DEFAULT_HZ = 20;

export function hasSubsonic1HzCap(caps: readonly string[]): boolean {
  return caps.includes(SUBSONIC_1HZ_CAP);
}

/** A motor szabálya szerint (S2a): a 0 és a 0 alatti ki, a többi kerekítve 10–60 közé áll. */
export function clampSubsonicHz(hz: number): number {
  if (!(hz > 0)) return 0;
  return Math.min(SUBSONIC_MAX_HZ, Math.max(SUBSONIC_MIN_HZ, Math.round(hz)));
}

export interface SubsonicRecommendation {
  /** A javasolt vágás (Hz). */
  hz: number;
  /** A hangfal mért alsó pontja (Hz), amire a javaslat szól; kétcsatornás mérésnél a kisebbik. */
  lowHz: number;
}

/** A mérés eredményéből a javaslat; null, ha a motor nem adott (régi motor, vagy 0: nincs javaslat). */
export function subsonicRecommendation(
  result: Pick<
    MeasurementResultMessage,
    "recommended_subsonic_hz" | "speaker_low_cutoff_hz" | "speaker_low_cutoff_left_hz" | "speaker_low_cutoff_right_hz"
  > | null
): SubsonicRecommendation | null {
  const hz = result?.recommended_subsonic_hz;
  if (typeof hz !== "number" || !Number.isFinite(hz) || hz < SUBSONIC_MIN_HZ || hz > SUBSONIC_MAX_HZ) return null;
  const lows = [result!.speaker_low_cutoff_hz, result!.speaker_low_cutoff_left_hz, result!.speaker_low_cutoff_right_hz]
    .filter((v): v is number => typeof v === "number" && Number.isFinite(v) && v > 0);
  return { hz: Math.round(hz), lowHz: lows.length ? Math.min(...lows) : 0 };
}

/** A mostani beállítás a javaslathoz képest: ugyanaz, többet vág (magasabb), kevesebbet vág, vagy ki van kapcsolva. */
export type SubsonicRecState = "set" | "higher" | "lower" | "off";

export function subsonicRecState(currentHz: number, recHz: number): SubsonicRecState {
  if (currentHz <= 0) return "off";
  if (currentHz === recHz) return "set";
  return currentHz > recHz ? "higher" : "lower";
}

/** Az „Alkalmaz” előtti mélyvágás-beállítás. */
export interface SubsonicSnapshot {
  subsonicHz: number;
  subMode?: number;
}

export const SUBSONIC_UNDO_STORAGE_KEY = "aq5.subsonicUndo";

export function readSubsonicUndo(): SubsonicSnapshot | null {
  try {
    const raw = localStorage.getItem(SUBSONIC_UNDO_STORAGE_KEY);
    if (!raw) return null;
    const s = JSON.parse(raw) as { v?: number; subsonicHz?: unknown; subMode?: unknown };
    if (!s || s.v !== 1 || typeof s.subsonicHz !== "number" || !Number.isFinite(s.subsonicHz)) return null;
    return {
      subsonicHz: s.subsonicHz,
      ...(typeof s.subMode === "number" && Number.isFinite(s.subMode) ? { subMode: s.subMode } : {}),
    };
  } catch {
    return null;
  }
}

export function writeSubsonicUndo(s: SubsonicSnapshot | null): void {
  try {
    if (s) localStorage.setItem(SUBSONIC_UNDO_STORAGE_KEY, JSON.stringify({ v: 1, ...s }));
    else localStorage.removeItem(SUBSONIC_UNDO_STORAGE_KEY);
  } catch {
    // tároló nélkül a visszavonás csak a munkamenetig él
  }
}
