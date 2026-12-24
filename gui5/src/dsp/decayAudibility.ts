// Mennyi ideig zenghet egy mély hang, mielőtt meghalljuk?
// Forrás: B. Fazenda, M. Stephenson, A. Goldberg: Perceptual thresholds for the effects of room modes as a function of
// modal decay, JASA 137(3), 2015, 1088–1098. A cikk összefoglalója a két adatsor végpontjait közli: zenével 0,51 s
// (63 Hz) és 0,12 s (250 Hz), mesterséges hanggal 0,9 s (32 Hz) és 0,17 s (200 Hz).
//
// NINCS MEGVALÓSÍTVA: a cikk táblázatának közbülső értékei (a cikk nem volt elérhető). A két végpont között a frekvencia
// logaritmusában egyenes vonallal számolunk, ezért a küszöb közelítő; a mesterséges adatsornak 63 Hz-nél törése van,
// amelyet az egyenes nem követ.

/** Melyik adatsorból jön a küszöb: zene, vagy (63 Hz alatt, ahol zenére nincs adat) mesterséges hang. */
export type DecayThresholdBasis = "music" | "artificial";

export interface DecayThreshold {
  /** Ennél hosszabb zengés hallható (s). */
  seconds: number;
  basis: DecayThresholdBasis;
}

type Point = readonly [hz: number, seconds: number];
const MUSIC: readonly [Point, Point] = [[63, 0.51], [250, 0.12]];
const ARTIFICIAL: readonly [Point, Point] = [[32, 0.9], [200, 0.17]];

const between = ([a, b]: readonly [Point, Point], f: number) =>
  a[1] + ((b[1] - a[1]) * Math.log(f / a[0])) / Math.log(b[0] / a[0]);

/** A hallhatósági küszöb egy frekvencián; 32 Hz alatt és 250 Hz fölött nincs adat (`null`). */
export function decayThreshold(f: number): DecayThreshold | null {
  if (!(f >= ARTIFICIAL[0][0]) || f > MUSIC[1][0]) return null;
  return f >= MUSIC[0][0]
    ? { seconds: between(MUSIC, f), basis: "music" }
    : { seconds: between(ARTIFICIAL, f), basis: "artificial" };
}

/**
 * Hallhatóan hosszú-e egy zengés. `t60` a 60 dB-re vetített lecsengési idő (s), pl. a motor `t60_s` mezője.
 * `null`: nincs ítélet (a lecsengés nem mérhető, vagy a frekvenciára nincs adat).
 */
export function decayAudibility(f: number, t60: number | null | undefined): (DecayThreshold & { audible: boolean }) | null {
  if (typeof t60 !== "number" || !Number.isFinite(t60) || t60 <= 0) return null;
  const th = decayThreshold(f);
  return th && { ...th, audible: t60 > th.seconds };
}
