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

/** A színskála mélysége: a kép legnagyobb értékétől (0 dB) ennyi fér a skálába; ami halkabb, a háttér színe. */
export const SPECTROGRAM_RANGE_DB = 60;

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

/** A kép egy cellája: az időpont sorszáma (−1: a mérés előtti csend oszlopa) és a frekvenciáé. */
export interface SpectrogramCell {
  ti: number;
  fi: number;
}

/** Használható-e a válasz: a tömbök mérete egyezik, és van mit rajzolni. */
export function spectrogramOk(s: AnalysisSpectrogramResult | null | undefined): s is AnalysisSpectrogramResult {
  return (
    !!s && s.t_ms.length > 1 && s.f.length > 1 && s.db.length === s.t_ms.length && s.db.every((row) => row.length === s.f.length)
  );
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

/** Kurzorlépés billentyűvel; a csend oszlopa (−1) csak akkor lépés, ha van adata. `null`: a billentyű nem lép. */
export function stepCell(s: AnalysisSpectrogramResult, c: SpectrogramCell, key: string, big: boolean): SpectrogramCell | null {
  const minT = hasSilence(s) ? -1 : 0;
  const d = big ? 10 : 1;
  const t = (v: number) => Math.max(minT, Math.min(s.t_ms.length - 1, v));
  const f = (v: number) => Math.max(0, Math.min(s.f.length - 1, v));
  switch (key) {
    case "ArrowRight":
      return { ...c, ti: t(c.ti + d) };
    case "ArrowLeft":
      return { ...c, ti: t(c.ti - d) };
    case "ArrowUp":
      return { ...c, fi: f(c.fi + d) };
    case "ArrowDown":
      return { ...c, fi: f(c.fi - d) };
    case "Home":
      return { ...c, ti: minT };
    case "End":
      return { ...c, ti: s.t_ms.length - 1 };
    default:
      return null;
  }
}

/** Az érték helye a színskálán: 0 = a skála alja (háttér), 1 = a legerősebb. */
export function rampPosition(db: number): number {
  return Math.max(0, Math.min(1, 1 + db / SPECTROGRAM_RANGE_DB));
}
