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

import type { MeasurementResultMessage, MonoParams } from "@/ws/protocol";

export const SUBSONIC_1HZ_CAP = "subsonic_1hz";
export const SUBSONIC_MIN_HZ = 10;
export const SUBSONIC_MAX_HZ = 60;
/** Az 1 Hz-es mód kikapcsolt csúszkájának kezdőértéke bekapcsoláskor (a régi alapértelmezett vágás). */
export const SUBSONIC_DEFAULT_HZ = 20;
/** Ennél mélyebb vagy egyenlő alsó határú hangfalhoz a motor nem javasol mélyvágást (M3). */
export const SUBSONIC_DEEP_SPEAKER_HZ = 24;
/** Ennél gyengébb jel-zaj viszonynál a motor nem ad biztos alsó határt (M4). */
export const SUBSONIC_MIN_SNR_DB = 12;
/** M8: ennél nagyobb veszteség a hangfal alsó határán figyelmeztetést ad (dB). */
export const SUBSONIC_WARN_SOFT_DB = 1;
/** M8: ennél nagyobb veszteség erősebb figyelmeztetést ad (dB); tiltás nincs. */
export const SUBSONIC_WARN_STRONG_DB = 3;

export function hasSubsonic1HzCap(caps: readonly string[]): boolean {
  return caps.includes(SUBSONIC_1HZ_CAP);
}

/** Az 1 Hz-es lépést nem ismerő motor vágásai: minden mást kikapcsolásnak vesz. */
export const SUBSONIC_LEGACY_HZ: readonly number[] = [10, 15, 20, 25, 30, 35];

/**
 * Szól-e a Mélyvágás: a DSP-lánc sorának BE/KI állása, a jelút és az aktív modulok száma is ebből jön. A módválasztó
 * (`subMode`) előtti motor csak bekapcsolt Mono mellett vágott; az újabb a Monótól függetlenül.
 */
export function isSubsonicOn(s: { monoBass: MonoParams; modules: { mono: boolean } }): boolean {
  return s.monoBass.subsonicHz > 0 && (s.monoBass.subMode !== undefined || s.modules.mono);
}

/** A bekapcsoláskor visszaálló frekvencia; a régebbi motornak a legközelebbi, általa ismert érték megy. */
export function subsonicOnHz(lastHz: number, caps: readonly string[]): number {
  const hz = clampSubsonicHz(lastHz) || SUBSONIC_DEFAULT_HZ;
  if (hasSubsonic1HzCap(caps)) return hz;
  return SUBSONIC_LEGACY_HZ.reduce((a, b) => (Math.abs(b - hz) < Math.abs(a - hz) ? b : a));
}

/** A motor szabálya szerint (S2a): a 0 és a 0 alatti ki, a többi kerekítve 10–60 közé áll. */
export function clampSubsonicHz(hz: number): number {
  if (!(hz > 0)) return 0;
  return Math.min(SUBSONIC_MAX_HZ, Math.max(SUBSONIC_MIN_HZ, Math.round(hz)));
}

/**
 * 4. rendű Butterworth felüláteresztő szűrő várható csillapítása (dB, pozitív szám) `freqHz` frekvencián:
 * `10 · log10(1 + (cutoffHz / freqHz)^8)`. Csak kijelzéshez és előnézethez; a javaslatot mindig a motor adja.
 */
export function subsonicLossDb(cutoffHz: number, freqHz: number): number {
  if (!(cutoffHz > 0) || !(freqHz > 0) || !Number.isFinite(cutoffHz) || !Number.isFinite(freqHz)) return 0;
  return 10 * Math.log10(1 + Math.pow(cutoffHz / freqHz, 8));
}

/** A megjelenített görbe pontjaira alkalmazott mélyvágás-előnézet (dB). */
export function applySubsonicToCurve(
  freqs: readonly number[],
  db: readonly number[],
  cutoffHz: number
): number[] {
  if (!(cutoffHz > 0)) return [...db];
  const out = new Array<number>(db.length);
  for (let i = 0; i < db.length; i++) {
    const v = db[i]!;
    const f = freqs[i]!;
    out[i] = Number.isFinite(v) && f > 0 ? v - subsonicLossDb(cutoffHz, f) : v;
  }
  return out;
}

export type SubsonicWarnLevel = "none" | "soft" | "strong";

/** M8: figyelmeztetési szint a hangfal mért alsó határán fellépő veszteség alapján. */
export function subsonicWarnLevel(cutoffHz: number, lowHz: number): SubsonicWarnLevel {
  if (!(cutoffHz > 0) || !(lowHz > 0)) return "none";
  const loss = subsonicLossDb(cutoffHz, lowHz);
  if (loss > SUBSONIC_WARN_STRONG_DB) return "strong";
  if (loss > SUBSONIC_WARN_SOFT_DB) return "soft";
  return "none";
}

export interface SubsonicRecommendation {
  /** A javasolt vágás (Hz). */
  hz: number;
  /** A hangfal mért alsó pontja (Hz), amire a javaslat szól; kétcsatornás mérésnél a kisebbik. */
  lowHz: number;
}

/** A hangfal mért alsó határa (Hz); kétcsatornás mérésnél a kisebbik. 0, ha nem ismert. */
export function speakerLowCutoffHz(
  result: Pick<
    MeasurementResultMessage,
    "speaker_low_cutoff_hz" | "speaker_low_cutoff_left_hz" | "speaker_low_cutoff_right_hz"
  > | null
): number {
  if (!result) return 0;
  const lows = [result.speaker_low_cutoff_hz, result.speaker_low_cutoff_left_hz, result.speaker_low_cutoff_right_hz]
    .filter((v): v is number => typeof v === "number" && Number.isFinite(v) && v > 0);
  return lows.length ? Math.min(...lows) : 0;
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
  return { hz: Math.round(hz), lowHz: speakerLowCutoffHz(result) };
}

export type SubsonicCardInfo =
  | { mode: "rec"; rec: SubsonicRecommendation; lowHz: number }
  | { mode: "deep"; rec: null; lowHz: number }
  | { mode: "unknown"; rec: null; lowHz: 0 };

/**
 * A mélyvágás-kártya alaphelyzete a mérés eredménye alapján:
 * - `rec` (M2): a motor adott javaslatot (10–60 Hz)
 * - `deep` (M3): nincs javaslat, mert a hangfal mélyre szól (alsó határ ≤ 24 Hz, megfelelő jel-zaj)
 * - `unknown` (M4): nincs javaslat, mert az alsó határ nem mérhető biztosan
 * - `null` (M5): régi motor vagy a mező hiányzik
 */
export function subsonicCardInfo(
  result: Pick<
    MeasurementResultMessage,
    | "recommended_subsonic_hz"
    | "speaker_low_cutoff_hz"
    | "speaker_low_cutoff_left_hz"
    | "speaker_low_cutoff_right_hz"
    | "snr_db"
  > | null
): SubsonicCardInfo | null {
  if (!result) return null;
  const rec = subsonicRecommendation(result);
  if (rec) return { mode: "rec", rec, lowHz: rec.lowHz };
  if (typeof result.recommended_subsonic_hz !== "number" || !Number.isFinite(result.recommended_subsonic_hz)) {
    return null;
  }
  const lowHz = speakerLowCutoffHz(result);
  const snrOk = typeof result.snr_db !== "number" || !Number.isFinite(result.snr_db) || result.snr_db >= SUBSONIC_MIN_SNR_DB;
  if (lowHz > 0 && lowHz <= SUBSONIC_DEEP_SPEAKER_HZ && snrOk) {
    return { mode: "deep", rec: null, lowHz };
  }
  return { mode: "unknown", rec: null, lowHz: 0 };
}

/**
 * M13: a méréssorozat azonosítója a mélyvágás-választás megjegyzéséhez. Újraszámoláskor (cél, mélyek/magasak
 * állítása) azonos marad; másik méréssorozat vagy fájl megnyitásakor megváltozik, és a választás alaphelyzetbe áll.
 */
export function subsonicSeriesKey(result: MeasurementResultMessage | null): string | null {
  if (!result) return null;
  const pts = Array.isArray(result.points) ? result.points : [];
  if (pts.length > 0) {
    return `pts:${pts.map((p) => `${p.id}:${p.measured_at ?? ""}`).join(",")}|${result.channel}`;
  }
  const firstDb = result.measured_dbs?.[0] ?? result.measured_left_dbs?.[0] ?? "";
  return `raw:${result.channel}|${result.speaker_low_cutoff_hz ?? ""}|${result.recommended_subsonic_hz ?? ""}|${result.cal_file ?? ""}|${result.freqs?.length ?? 0}|${firstDb}`;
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
  /** A szobakorrekcióval együtt ment-e be (hogy a fő Visszavonás gomb is visszaállítsa). */
  withRoom?: boolean;
  /** A beállított célfrekvencia (ha a motor ettől eltérőt jelent megerősítés után, kézi módosítás történt). */
  appliedHz?: number;
}

const SUBSONIC_LAST_STORAGE_KEY = "aq5.subsonicLastHz";

/** A legutóbb beállított vágás: kikapcsolás és újratöltés után is ez jön vissza (a motor kikapcsolva csak 0-t tárol). */
export function readSubsonicLastHz(): number {
  try {
    return clampSubsonicHz(Number(localStorage.getItem(SUBSONIC_LAST_STORAGE_KEY))) || SUBSONIC_DEFAULT_HZ;
  } catch {
    return SUBSONIC_DEFAULT_HZ;
  }
}

export function writeSubsonicLastHz(hz: number): void {
  try {
    localStorage.setItem(SUBSONIC_LAST_STORAGE_KEY, String(hz));
  } catch {
    // tároló nélkül a frekvencia csak a munkamenetig él
  }
}

export const SUBSONIC_UNDO_STORAGE_KEY = "aq5.subsonicUndo";

export function readSubsonicUndo(): SubsonicSnapshot | null {
  try {
    const raw = localStorage.getItem(SUBSONIC_UNDO_STORAGE_KEY);
    if (!raw) return null;
    const s = JSON.parse(raw) as {
      v?: number;
      subsonicHz?: unknown;
      subMode?: unknown;
      withRoom?: unknown;
      appliedHz?: unknown;
    };
    if (!s || s.v !== 1 || typeof s.subsonicHz !== "number" || !Number.isFinite(s.subsonicHz)) return null;
    return {
      subsonicHz: s.subsonicHz,
      ...(typeof s.subMode === "number" && Number.isFinite(s.subMode) ? { subMode: s.subMode } : {}),
      ...(s.withRoom === true ? { withRoom: true } : {}),
      ...(typeof s.appliedHz === "number" && Number.isFinite(s.appliedHz) ? { appliedHz: s.appliedHz } : {}),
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
