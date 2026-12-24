// „Zaj vagy zengés”: a szoba zengéseinek és az állandó zajoknak a listája, és az idő–frekvencia kép. A számokat a motor
// adja (`analysis_request` `resonances` és `spectrogram`); itt csak a kérés állandói, a feliratok számai és a kép
// tiszta leképezése van. Rajzolás nincs benne.

import type {
  AnalysisResonancesResult,
  AnalysisSpectrogramResult,
  RoomResonance,
  RoomSteadyNoise,
} from "@/ws/protocol";

/** A motor képessége a zengéslistához és a `measurement_result.noise_dbs`-hez; nélküle a kérés nem küldhető. */
export const ROOM_RESONANCES_CAP = "room_resonances";
/** Az idő–frekvencia kép képessége. */
export const ROOM_SPECTROGRAM_CAP = "room_spectrogram";

/**
 * A kért kép: a zengések és a tipikus állandó zajok sávja (20–500 Hz), a hang utáni 0,8 s. A motor a méretet levághatja,
 * és a rövidebb impulzusválasz rövidebb képet ad: a tényleges méret mindig a válasz `t_ms` és `f` tömbje.
 */
export const SPECTROGRAM_REQUEST = { range_ms: 800, slices: 120, points: 120, f_min: 20, f_max: 500 } as const;

/** A Spektrogram és a Vízesés két gyorsgombja: a mély rész nagyban, illetve a teljes hangtartomány. */
export type DecayBandId = "low" | "full";
export interface DecayBand {
  fMin: number;
  fMax: number;
}
export const DECAY_BANDS: Readonly<Record<DecayBandId, DecayBand>> = {
  low: { fMin: 10, fMax: 200 },
  full: { fMin: 20, fMax: 20000 },
};

/** A Spektrogram alap időtartománya (ms), egyben a leghosszabb kérhető. */
export const SPECTROGRAM_RANGE_MS = 1000;

/** A Spektrogram nézet kérése egy sávra: 240 frekvencia × 125 idő, ez a motor cellakorlátja (30 000). */
export function spectrogramRequest(band: DecayBand | undefined, rangeMs = SPECTROGRAM_RANGE_MS) {
  return band ? { range_ms: rangeMs, slices: 125, points: 240, f_min: band.fMin, f_max: band.fMax } : SPECTROGRAM_REQUEST;
}

/**
 * A Vízesés kérése egy sávra: 120 szelet × 240 frekvencia. A régebbi motor hibaüzenet nélkül 30 × 200-ra vágja; a kép mindig a
 * válasz tömbjeiből készül. Az ablak a motor alapértéke; az idő alapból 300 ms.
 */
export function csdRequest(band: DecayBand | undefined, rangeMs?: number) {
  return band ? { slices: 120, points: 240, f_min: band.fMin, f_max: band.fMax, ...(rangeMs ? { range_ms: rangeMs } : {}) } : {};
}

/** Ennél kisebb többlettel (dB) a legnagyobb szint az állandó zajé: ott a „hol a legerősebb” idejének nincs értelme. */
const PEAK_OVER_NOISE_DB = 3;

/**
 * „Hol a legerősebb”: frekvenciánként a legnagyobb szint ideje a hang megérkezésétől (ms). `null`: nincs érték, vagy a
 * legnagyobb szint is a mérés előtti csend zaja.
 */
export function peakTimes(s: AnalysisSpectrogramResult): Array<number | null> {
  return s.f.map((_, k) => {
    let best: number | null = null;
    let at = -1;
    s.t_ms.forEach((ms, i) => {
      const v = ms >= 0 ? s.db[i]![k] : null;
      if (typeof v === "number" && Number.isFinite(v) && (best === null || v > best)) {
        best = v;
        at = i;
      }
    });
    if (best === null) return null;
    const noise = s.noise_db?.[k];
    return typeof noise === "number" && best < noise + PEAK_OVER_NOISE_DB ? null : s.t_ms[at]!;
  });
}

const fmt = (lang: string, v: number, max: number, min = 0) =>
  new Intl.NumberFormat(lang || "en", { maximumFractionDigits: max, minimumFractionDigits: min, useGrouping: false }).format(v);

/** Frekvencia a listákban: 100 Hz alatt egy tizedesig („36,8 Hz”, „50 Hz”), fölötte egészre („121 Hz”). */
export function hzText(hz: number, lang: string): string {
  return `${fmt(lang, hz, hz < 99.95 ? 1 : 0)} Hz`;
}

/** Az állandó zaj frekvenciája: hálózati eredetnél a névleges érték (50, 100 …), másnál a mért. */
export function noiseHzText(n: RoomSteadyNoise, lang: string): string {
  return hzText(n.mains_hz && n.harmonic ? n.mains_hz * n.harmonic : n.hz, lang);
}

/** Ennyivel emelkedik ki a környezetéből: „+9,9 dB”. */
export function levelText(db: number, lang: string): string {
  return `${db >= 0 ? "+" : "−"}${fmt(lang, Math.abs(db), 1, 1)} dB`;
}

/**
 * A lecsengési idő egy tizedesre („0,7 s”): mérések között ennél jobban szór. `null`: bizonytalan vagy nem
 * meghatározható, ilyenkor nincs szám (a felület szóval jelzi).
 */
export function decayTimeText(r: RoomResonance, lang: string): string | null {
  if (!r.reliable || typeof r.t60_s !== "number" || !Number.isFinite(r.t60_s)) return null;
  return r.t60_s < 0.1 ? `< ${fmt(lang, 0.1, 1, 1)} s` : `${fmt(lang, r.t60_s, 1, 1)} s`;
}

/** Hálózati eredetű-e a zaj (50 vagy 60 Hz, vagy a többszöröse). */
export function isMains(n: RoomSteadyNoise): boolean {
  return typeof n.mains_hz === "number" && n.mains_hz > 0;
}

/** A kép egy cellája: az időpont sorszáma (−1: a mérés előtti csend sávja) és a frekvenciáé. */
export interface SpectrogramCell {
  ti: number;
  fi: number;
}

/** A látható cellák sorszáma (első, utolsó) időben és frekvenciában: a kurzor ezen belül mozog. */
export interface CellBounds {
  t: readonly [number, number];
  f: readonly [number, number];
}

/** A cella a látható részbe szorítva; a csend sávja (−1) mindig látszik. */
export function clampCell(c: SpectrogramCell, b: CellBounds): SpectrogramCell {
  const ti = c.ti < 0 ? c.ti : Math.max(b.t[0], Math.min(b.t[1], c.ti));
  return { ti, fi: Math.max(b.f[0], Math.min(b.f[1], c.fi)) };
}

/** Használható-e a válasz: a tömbök mérete egyezik, és van mit rajzolni. */
export function spectrogramOk(s: AnalysisSpectrogramResult | null | undefined): s is AnalysisSpectrogramResult {
  return (
    !!s && s.t_ms.length > 1 && s.f.length > 1 && s.db.length === s.t_ms.length && s.db.every((row) => row.length === s.f.length)
  );
}

/** A csend elemzése a mért görbe rácsán készül, ami 20 Hz-nél kezdődik: alatta a motor a legalsó értéket ismétli. */
const SILENCE_MIN_HZ = 19.9;

/** A kép adata, a csend 20 Hz alatti (nem mért) értékei nélkül: ott „nem dönthető el”. */
export function cleanSpectrogram(s: AnalysisSpectrogramResult): AnalysisSpectrogramResult {
  if (!hasSilence(s) || s.f[0]! >= SILENCE_MIN_HZ) return s;
  return { ...s, noise_db: s.noise_db!.map((v, k) => (s.f[k]! < SILENCE_MIN_HZ ? null : v)) };
}

/** Megvan-e a mérés előtti csend szintje a kép skáláján (régebbi mérésnél hiányzik). */
export function hasSilence(s: AnalysisSpectrogramResult): boolean {
  return Array.isArray(s.noise_db) && s.noise_db.length === s.f.length;
}

/** A cella értéke; `null`: ott nem dönthető el. */
export function cellValue(s: AnalysisSpectrogramResult, c: SpectrogramCell): number | null {
  const v = c.ti < 0 ? s.noise_db?.[c.fi] : s.db[c.ti]?.[c.fi];
  return typeof v === "number" && Number.isFinite(v) ? v : null;
}

/** A legközelebbi rácspont sorszáma egy növekvő tömbben; `log`: logaritmikus távolsággal (frekvencia). */
export function nearestIndex(xs: readonly number[], v: number, log = false): number {
  const g = (x: number) => (log ? Math.log(x) : x);
  let best = 0;
  xs.forEach((x, i) => {
    if (Math.abs(g(x) - g(v)) < Math.abs(g(xs[best]!) - g(v))) best = i;
  });
  return best;
}

/** Bizonytalan zengés csak akkor kap feliratot a képen, ha legalább ennyivel (dB) kiemelkedik. */
const MARK_MIN_LEVEL_DB = 6;

/**
 * Ami a képen feliratot kap: a biztos állandó zajok, és a zengések közül a megbízhatók meg a nagyon kiemelkedők (ezek
 * kérdőjellel). A többi a „Zaj vagy zengés” listájában van: egy gyenge, bizonytalan vonal felirata többet állítana, mint amit
 * a mérés mutat.
 */
export function spectrogramMarks(r: AnalysisResonancesResult | null): Array<{ hz: number; noise: RoomSteadyNoise | null; sure: boolean }> {
  if (!r) return [];
  const modes = r.items.filter((x) => x.reliable || (x.level_db >= MARK_MIN_LEVEL_DB && !x.flags.includes("near_noise")));
  return [
    ...r.noises.filter((n) => !n.uncertain).map((n) => ({ hz: n.hz, noise: n, sure: true })),
    ...modes.sort((a, b) => b.level_db - a.level_db).map((x) => ({ hz: x.hz, noise: null, sure: x.reliable })),
  ];
}

/** A kurzor kezdőhelye: a legerősebb állandó zaj (ha nincs, a legkiugróbb zengés, különben 50 Hz) 400 ms-nál. */
export function defaultCell(s: AnalysisSpectrogramResult, r: AnalysisResonancesResult | null): SpectrogramCell {
  const inRange = (hz: number) => hz >= s.f[0]! && hz <= s.f[s.f.length - 1]!;
  const ti = nearestIndex(s.t_ms, 400);
  const at = (hz: number) => nearestIndex(s.f, hz, true);
  const loudest = (r?.noises ?? [])
    .filter((n) => inRange(n.hz))
    .sort((a, b) => (cellValue(s, { ti, fi: at(b.hz) }) ?? -999) - (cellValue(s, { ti, fi: at(a.hz) }) ?? -999))[0];
  const mode = [...(r?.items ?? [])].filter((x) => inRange(x.hz)).sort((a, b) => b.level_db - a.level_db)[0];
  return { ti, fi: at(loudest?.hz ?? mode?.hz ?? 50) };
}

/**
 * Kurzorlépés billentyűvel, a kép irányai szerint: ← → frekvencia, ↓ későbbi, ↑ korábbi idő, Home / End a frekvencia két vége.
 * A csend sávja (−1, legfelül) csak akkor lépés, ha van adata. `b`: a látható cellák (alapból az egész kép). `null`: a billentyű nem lép.
 */
export function stepCell(
  s: AnalysisSpectrogramResult,
  c: SpectrogramCell,
  key: string,
  big: boolean,
  b: CellBounds = { t: [0, s.t_ms.length - 1], f: [0, s.f.length - 1] }
): SpectrogramCell | null {
  const d = big ? 10 : 1;
  // A csend sávja a legfelső látható sor fölött áll: onnan egy lépés az első látható időpont
  const from = c.ti < 0 ? b.t[0] - 1 : c.ti;
  const t = (v: number) => (v < b.t[0] ? (hasSilence(s) ? -1 : b.t[0]) : Math.min(b.t[1], v));
  const f = (v: number) => Math.max(b.f[0], Math.min(b.f[1], v));
  switch (key) {
    case "ArrowRight":
      return { ...c, fi: f(c.fi + d) };
    case "ArrowLeft":
      return { ...c, fi: f(c.fi - d) };
    case "ArrowDown":
      return { ...c, ti: t(from + d) };
    case "ArrowUp":
      return { ...c, ti: t(from - d) };
    case "Home":
      return { ...c, fi: b.f[0] };
    case "End":
      return { ...c, fi: b.f[1] };
    default:
      return null;
  }
}
