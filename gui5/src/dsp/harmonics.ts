/**
 * Felharmonikusok (caps „harmonics”, `include/harmonics_json.hpp`): a beállítás alakja, a hangulatok, és a Hangulatok
 * színpadának számított képe. A felület itt nem hangot számol: a spektrumból és a beállított mértékből rajzol.
 */
import { sampleSpectrumAtFreq } from "@/dsp/eqMath";
import type { ClientMessage } from "@/ws/protocol";

export const HARMONICS_CAP = "harmonics";
export const MAX_BANDS = 5;
/** A 2., 3., 4., 5. felharmonikus legnagyobb mértéke (%), mint a motorban (kHarmMaxPct). */
export const MAX_PCT = [20, 15, 8, 6] as const;
/** A „Kivezérlés” itt adja a névleges teljes kivezérlést, a jelleggörbe x = 1 pontját (kTubeRealistic). */
export const TUBE_REALISTIC = 200 / 3;
/** Eddig valósághű a kivezérlés: egyvégűnél a névlegesig, ellenüteműnél addig, amíg a torzítás el nem éri az adatlap legnagyobb értékét (kTubeLimitPushPull). */
export const tubeLimit = (topology: number): number => (topology === 0 ? TUBE_REALISTIC : 59);
export const TUBE_MISMATCH_PCT = [0, 5, 10] as const;

export interface HarmonicsTube {
  topology: number;
  drive: number;
  mismatch: number;
  load: number;
}

export interface HarmonicsParams {
  mode: number;
  amount: number;
  bands: number;
  xover: number[];
  on: boolean[];
  pct: number[][];
  dynamics: number;
  match: boolean;
  solo: number;
  compare: boolean;
  tube: HarmonicsTube;
}

export type HarmonicsPatch = Partial<Omit<HarmonicsParams, "tube">> & { tube?: Partial<HarmonicsTube> };

/** Az élő érték (spectrum.hx): a bemenő csúcs a névlegeshez képest, a futó görbe H2–H5 értéke, és az ellenütemű munkapont eltolódása (V). */
export interface HarmonicsLive {
  in: number;
  shift?: number;
  db: Array<number | null>;
}

export interface HarmonicsModel {
  drive: number;
  topology: number;
  x: number[];
  y: number[];
  /** Ellenüteműnél: az eltolódott munkapontok (V) és a görbéik; az élő görbe a kettő között egyenesen vált. */
  shifts?: number[];
  curves?: number[][];
  load: { freq: number[]; db: number[] } | null;
}

/** Az ajánlott határok 3, 4 és 5 sávnál (terv 1. pont). */
export const DEFAULT_XOVER: Readonly<Record<number, readonly number[]>> = {
  3: [200, 2500],
  4: [150, 1000, 5000],
  5: [120, 500, 2200, 7000],
};

export type MoodId = "warmth" | "midrange" | "bright" | "bass" | "presence" | "lowmid" | "tape";

/**
 * A hangulatok a négy ajánlott sávra, a hallgatási próbák (2026-12-27 és 28) szerint hangolva: 100 %-on se legyen zavaros. A
 * viselkedésük „Hangerővel erősödő”, mert halk részeken az Egyenletes mellékhangjait nem fedi el semmi. A Fényes magas kivétel:
 * ott a sáv maga olyan halk, hogy az erősödő módban nem hallatszana. A Meleg középhang ereje az alsó középsávban van: a
 * 2–4,5 kHz-re eső kísérőhangokat ott nem fedi el a zene, és 100 %-on zavartak.
 */
export const MOODS: ReadonlyArray<{ id: MoodId; dynamics: 0 | 1; pct: readonly (readonly number[])[] }> = [
  { id: "warmth", dynamics: 1, pct: [[3, 0, 0, 0], [8, 0, 1.5, 0], [5, 0, 0, 0], [2, 0, 0, 0]] },
  { id: "midrange", dynamics: 1, pct: [[5, 0, 0, 0], [16, 2, 5, 0], [4, 1.5, 1, 0], [0, 0, 0, 0]] },
  { id: "bright", dynamics: 0, pct: [[0, 0, 0, 0], [0, 0, 0, 0], [4.5, 3, 0, 0], [12, 7.5, 1.5, 0]] },
  { id: "bass", dynamics: 1, pct: [[20, 15, 8, 4], [15, 7, 3, 1], [3, 0, 0, 0], [0, 0, 0, 0]] },
  { id: "presence", dynamics: 1, pct: [[0, 0, 0, 0], [6, 6, 2, 1], [14, 12, 2, 3], [6, 4, 0, 0]] },
  { id: "lowmid", dynamics: 1, pct: [[6, 2, 2, 0], [12, 4, 5, 1], [6, 3, 2, 0], [0, 0, 0, 0]] },
  { id: "tape", dynamics: 1, pct: [[2.5, 10, 0, 2.5], [2.5, 11, 0, 3.5], [1, 6, 0, 2.5], [0, 2.5, 0, 0]] },
];

const five = (pct: readonly (readonly number[])[]): number[][] =>
  Array.from({ length: MAX_BANDS }, (_, b) => [...(pct[Math.min(b, pct.length - 1)] ?? [0, 0, 0, 0])]);

const xover4 = (n: number): number[] => {
  const d = DEFAULT_XOVER[n]!;
  return Array.from({ length: MAX_BANDS - 1 }, (_, i) => d[i] ?? Math.min(14000, d[d.length - 1]! * 2 ** (i - d.length + 1)));
};

export const DEFAULT_HARMONICS: HarmonicsParams = {
  mode: 0,
  amount: 100,
  bands: 4,
  xover: [150, 1000, 5000, 10000],
  on: [true, true, true, true, true],
  pct: five(MOODS[0]!.pct),
  dynamics: MOODS[0]!.dynamics,
  match: true,
  solo: 0,
  compare: false,
  tube: { topology: 0, drive: 40, mismatch: 1, load: 0 },
};

const num = (v: unknown, d: number) => (typeof v === "number" && Number.isFinite(v) ? v : d);
const flag = (v: unknown, d: boolean) => (typeof v === "boolean" ? v : typeof v === "number" ? v !== 0 : d);
const row = (v: unknown, d: number[], n: number) =>
  Array.isArray(v) && v.length === n && v.every((x) => typeof x === "number" && Number.isFinite(x)) ? (v as number[]).slice() : d;

/** A `state.harmonics` (vagy a profil ugyanilyen része); a hiányzó vagy hibás mező a mostani értéket hagyja. */
export function parseHarmonics(raw: unknown, prev: HarmonicsParams): HarmonicsParams {
  if (!raw || typeof raw !== "object") return prev;
  const m = raw as Record<string, unknown>;
  const t = (m.tube && typeof m.tube === "object" ? m.tube : {}) as Record<string, unknown>;
  const pct = m.pct;
  return {
    mode: num(m.mode, prev.mode),
    amount: num(m.amount, prev.amount),
    bands: num(m.bands, prev.bands),
    xover: row(m.xover, prev.xover, MAX_BANDS - 1),
    on: Array.isArray(m.on) && m.on.length === MAX_BANDS ? m.on.map((v, i) => flag(v, prev.on[i]!)) : prev.on,
    pct: Array.isArray(pct) && pct.length === MAX_BANDS ? pct.map((r, i) => row(r, prev.pct[i]!, 4)) : prev.pct,
    dynamics: num(m.dynamics, prev.dynamics),
    match: flag(m.match, prev.match),
    solo: num(m.solo, prev.solo),
    compare: flag(m.compare, prev.compare),
    tube: {
      topology: num(t.topology, prev.tube.topology),
      drive: num(t.drive, prev.tube.drive),
      mismatch: num(t.mismatch, prev.tube.mismatch),
      load: num(t.load, prev.tube.load),
    },
  };
}

export function mergeHarmonics(prev: HarmonicsParams, patch: HarmonicsPatch): HarmonicsParams {
  return { ...prev, ...patch, tube: { ...prev.tube, ...patch.tube } };
}

/** A módosítás üzenetmezői (és a profil ugyanilyen része): a kapcsolók 0 / 1-ként. Az A/B külön üzenet. */
export type HarmonicsFields = Omit<Extract<ClientMessage, { type: "set_harmonics" }>, "type">;
export function harmonicsFields({ on, match, compare: _compare, ...rest }: HarmonicsPatch): HarmonicsFields {
  return { ...rest, ...(on && { on: on.map(Number) }), ...(match !== undefined && { match: Number(match) }) };
}

/** A profil láncába kerülő rész: az A/B és az önálló sáv nem profiladat. */
export function harmonicsForProfile({ solo: _solo, ...rest }: HarmonicsParams): HarmonicsFields {
  return harmonicsFields(rest);
}

/** Egy hangulat beállítása: négy sáv az ajánlott határokkal. A „Mennyi legyen?” marad; a viselkedés a hangulaté. */
export function moodPatch(id: MoodId): HarmonicsPatch {
  const m = MOODS.find((x) => x.id === id)!;
  return { mode: 0, bands: 4, xover: xover4(4), on: [true, true, true, true, true], pct: five(m.pct), dynamics: m.dynamics, solo: 0 };
}

/** Egyenletes viselkedésnél a hatás halk résznél is teljes erővel szól: 30 % ott kb. akkora, mint 100 % az erősödőnél (mérve). */
export const EVEN_AMOUNT = 30;

/** Az Egyenletesre váltás levitte a mértéket: `from` %-ról, és melyik profil szólt akkor. */
export interface HarmonicsEased {
  from: number;
  profile: string | null;
}

/** Érvényes-e még az átállás jelzése és visszavonása: a felhasználó azóta nem nyúlt hozzá, és nem váltott profilt. */
export function easedNow(p: Pick<HarmonicsParams, "mode" | "dynamics" | "amount">, eased: HarmonicsEased | null, profile: string | null): boolean {
  return eased !== null && eased.profile === profile && p.mode === 0 && p.dynamics === 0 && p.amount === EVEN_AMOUNT;
}

/**
 * Kézi váltás a két viselkedés közt. Egyenletesre a mérték legfeljebb EVEN_AMOUNT marad, vissza pedig a régi, ha közben nem
 * változott. Az eleve Egyenletesre hangolt hangulathoz (Fényes magas) nem nyúl.
 */
export function behaviourPatch(p: HarmonicsParams, dynamics: 0 | 1, eased: HarmonicsEased | null, profile: string | null): { patch: HarmonicsPatch; eased: HarmonicsEased | null } {
  if (dynamics === 1) return { patch: easedNow(p, eased, profile) ? { dynamics, amount: eased!.from } : { dynamics }, eased: null };
  const mood = moodOf(p);
  const tuned = mood !== null && MOODS.find((m) => m.id === mood)!.dynamics === 0;
  if (p.dynamics === 0) return { patch: { dynamics }, eased };
  return tuned || p.amount <= EVEN_AMOUNT ? { patch: { dynamics }, eased: null } : { patch: { dynamics, amount: EVEN_AMOUNT }, eased: { from: p.amount, profile } };
}

/** Melyik hangulat szól; `null`: saját beállítás. */
export function moodOf(p: HarmonicsParams): MoodId | null {
  if (p.bands !== 4 || p.on.slice(0, 4).some((v) => !v)) return null;
  if (DEFAULT_XOVER[4]!.some((f, i) => Math.abs(p.xover[i]! - f) > 0.5)) return null;
  const same = (pct: readonly (readonly number[])[]) => pct.every((r, b) => r.every((v, k) => Math.abs(v - p.pct[b]![k]!) < 0.05));
  return MOODS.find((m) => same(m.pct))?.id ?? null;
}

/**
 * A sávok alapértékei a dupla kattintáshoz: a mostani beállításhoz legközelebbi hangulaté. Egy elhúzott csúszka után a
 * `moodOf` már „Saját”-ot mond, ezért itt az dönt, melyik hangulattal egyezik a legtöbb érték (egyenlőnél a kisebb eltérés).
 * 3 és 5 sávnál a hangulat átosztott értékei számítanak. Állapot nélküli, így mentett profilnál és újraindítás után is jó.
 */
export function defaultPct(p: HarmonicsParams): number[][] {
  let best: number[][] = [], hits = -1, diff = 0;
  for (const m of MOODS) {
    const mood = mergeHarmonics(DEFAULT_HARMONICS, moodPatch(m.id));
    const pct = (p.bands === mood.bands ? mood.pct : rebandPatch(mood, p.bands).pct!).slice(0, p.bands);
    const d = pct.flatMap((r, b) => r.map((v, k) => Math.abs(v - p.pct[b]![k]!)));
    const h = d.filter((v) => v < 0.05).length, sum = d.reduce((a, v) => a + v, 0);
    if (h > hits || (h === hits && sum < diff)) [best, hits, diff] = [pct, h, sum];
  }
  return best;
}

/** A pillanatnyi jelleggörbe: a két szomszédos munkapont görbéje között, ahogy a motor is számol. */
export function curveNow(m: Pick<HarmonicsModel, "y" | "shifts" | "curves">, shift = 0): number[] {
  const { shifts, curves } = m;
  if (!shifts || !curves || curves.length !== shifts.length || shifts.length < 2 || !(shift > 0)) return m.y;
  let i = 0;
  while (i < shifts.length - 2 && shift > shifts[i + 1]!) i++;
  const w = Math.min(1, (shift - shifts[i]!) / (shifts[i + 1]! - shifts[i]!));
  return curves[i]!.map((v, k) => v + w * (curves[i + 1]![k]! - v));
}

/** A legtöbb felharmonikust hozzáadó sáv (egyezésnél a mélyebb). */
export function strongestBand(p: Pick<HarmonicsParams, "bands" | "pct">): number {
  const sum = p.pct.slice(0, p.bands).map((r) => r.reduce((a, v) => a + v, 0));
  return sum.indexOf(Math.max(...sum));
}

/** A sávok széle Hz-ben (bands + 1 érték). */
export function bandEdges(p: Pick<HarmonicsParams, "bands" | "xover">): number[] {
  return [20, ...p.xover.slice(0, p.bands - 1), 22000];
}

export function bandAt(p: Pick<HarmonicsParams, "bands" | "xover">, f: number): number {
  let b = 0;
  while (b < p.bands - 1 && f >= p.xover[b]!) b++;
  return b;
}

/** Más sávszám: az ajánlott határok; egy új sáv annak a régi sávnak az értékeit kapja, amelyikbe a közepe esik. */
export function rebandPatch(p: HarmonicsParams, bands: number): HarmonicsPatch {
  const xover = xover4(bands);
  const e = bandEdges({ bands, xover });
  const from = Array.from({ length: MAX_BANDS }, (_, b) => bandAt(p, b < bands ? Math.sqrt(e[b]! * e[b + 1]!) : 21000));
  return { bands, xover, pct: from.map((o) => p.pct[o]!.slice()), on: from.map((o) => p.on[o]!), solo: 0 };
}

/** Egy határ mozgatása: a szomszédoktól legalább 1,25-szörös távolság, 40 Hz – 14 kHz (a motor szabálya). */
export function moveXover(p: Pick<HarmonicsParams, "bands" | "xover">, i: number, hz: number): number[] {
  const lo = i > 0 ? p.xover[i - 1]! * 1.25 : 40;
  const hi = i < p.bands - 2 ? p.xover[i + 1]! / 1.25 : 14000;
  const next = p.xover.slice();
  next[i] = Math.round(Math.min(hi, Math.max(lo, hz)));
  return next;
}

/** Egy sáv ténylegesen szóló mértékei (0 … 0,2): a „Mennyi legyen?”, a ki/be és az önálló sáv szerint. */
export function audiblePct(p: HarmonicsParams, band: number): number[] {
  const on = p.on[band] && (p.solo === 0 || p.solo === band + 1);
  return p.pct[band]!.map((v) => (on ? (v / 100) * (p.amount / 100) : 0));
}

/**
 * A hozzáadott rész az eredetihez képest f-en (amplitúdóarány), a páros és a páratlan külön. Számított kép: a spektrum
 * f/2 … f/5 pontjain lévő hangból, az ottani sáv mértékével. A „Hangerővel erősödő” mód szintfüggését nem mutatja.
 */
export function addedRatio(p: HarmonicsParams, f: number, levels: readonly number[], f0?: number): { even: number; odd: number } {
  const here = sampleSpectrumAtFreq(f, levels, f0);
  if (here <= 0.02) return { even: 0, odd: 0 };
  const part = (k: number) => {
    const src = f / k;
    if (src < 20) return 0;
    const h = audiblePct(p, bandAt(p, src))[k - 2]!;
    return h > 0 ? h * 10 ** (((sampleSpectrumAtFreq(src, levels, f0) - here) * 90) / 20) : 0;
  };
  return { even: part(2) + part(4), odd: part(3) + part(5) };
}

/** A rajz nagyítása: a kis arány is látszik, a nagy nem nő a kép fölé (0 … 1). */
export const magnify = (ratio: number): number => (ratio > 0 ? 1 - Math.exp(-Math.sqrt(ratio) * 1.6) : 0);

/** Van-e hallható hatás (a motor harm::active szabálya). */
export function hasEffect(p: HarmonicsParams): boolean {
  if (p.mode !== 0) return p.tube.drive > 0 || p.tube.load > 0;
  return Array.from({ length: p.bands }, (_, b) => audiblePct(p, b)).some((r) => r.some((v) => v > 0));
}
