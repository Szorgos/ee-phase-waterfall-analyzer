/**
 * Kompresszor (caps „compressor”, `include/compressor_json.hpp`): a beállítás alakja és a kész módok. A felület a motor
 * élő értékeit rajzolja (spectrum.cx), maga nem számol hangot.
 */
import type { ClientMessage } from "@/ws/protocol";

export const COMPRESSOR_CAP = "compressor";
export const COMP_MAX_BANDS = 4;

export interface CompressorParams {
  amount: number;
  bands: number;
  xover: number[];
  on: boolean[];
  pct: number[];
  attack: number;
  release: number;
  maxUp: number;
  maxDown: number;
  floor: number;
  sidechain: number;
  match: boolean;
  compare: boolean;
}
export type CompressorPatch = Partial<CompressorParams>;

/** Az élő érték (dB): be- és kimenő szint, a felvétel átlaga, sávonként a pillanatnyi változtatás és a szint. */
export interface CompressorLive {
  in: number;
  out: number;
  ref: number;
  gain: number[];
  level: number[];
}

export type CompPresetId = "night" | "background" | "noisy";
type Tone = Omit<CompressorParams, "match" | "compare">;

/** A kész módok, a motoréval azonos értékekkel (`include/dynamics.hpp`, makePreset). */
export const COMP_PRESETS: ReadonlyArray<{ id: CompPresetId } & Omit<Tone, "on">> = [
  { id: "night", amount: 65, bands: 1, xover: [160, 2500, 6000], pct: [100, 100, 100, 100], attack: 12, release: 350, maxUp: 12, maxDown: 22, floor: 45, sidechain: 0 },
  { id: "background", amount: 25, bands: 1, xover: [150, 1000, 5000], pct: [100, 100, 100, 100], attack: 30, release: 700, maxUp: 8, maxDown: 12, floor: 42, sidechain: 100 },
  { id: "noisy", amount: 55, bands: 3, xover: [180, 3000, 6000], pct: [85, 100, 90, 100], attack: 15, release: 300, maxUp: 15, maxDown: 14, floor: 50, sidechain: 80 },
];

/** Egy mód beállítása; az A/B és a kiegyenlítése marad. */
export function compPresetPatch(id: CompPresetId): CompressorPatch {
  const { id: _id, ...p } = COMP_PRESETS.find((x) => x.id === id)!;
  return { ...p, xover: [...p.xover], pct: [...p.pct], on: [true, true, true, true] };
}

export const DEFAULT_COMPRESSOR: CompressorParams = { ...(compPresetPatch("night") as Tone), match: true, compare: false };

/** Az ajánlott határok sávszámonként; egy sávnál nem számítanak. */
const BAND_XOVER: Readonly<Record<number, number[]>> = { 3: [160, 2500, 6000], 4: [150, 1000, 5000] };

export function compBandsPatch(bands: number): CompressorPatch {
  return { bands, on: [true, true, true, true], pct: [100, 100, 100, 100], ...(BAND_XOVER[bands] && { xover: [...BAND_XOVER[bands]!] }) };
}

/** Melyik mód szól; `null`: saját beállítás. A mérték („Mennyire legyen egyenletes?”) szabadon állítható mellette. */
export function compPresetOf(p: CompressorParams): CompPresetId | null {
  const near = (a: number, b: number) => Math.abs(a - b) < 0.05;
  const hit = COMP_PRESETS.find(
    (q) =>
      q.bands === p.bands &&
      p.on.slice(0, p.bands).every(Boolean) &&
      q.pct.slice(0, q.bands).every((v, i) => near(v, p.pct[i]!)) &&
      q.xover.slice(0, q.bands - 1).every((v, i) => near(v, p.xover[i]!)) &&
      (["attack", "release", "maxUp", "maxDown", "floor", "sidechain"] as const).every((k) => near(q[k], p[k])),
  );
  return hit?.id ?? null;
}

/**
 * A csúszkák alapértékei a dupla kattintáshoz: a legközelebbi módé. Egy elállított érték után a `compPresetOf` már nem
 * talál módot, ezért itt az dönt, melyikkel egyezik a legtöbb (egyenlőnél az első). A mód sávszámától eltérő sávozásnál a
 * sávok mértéke az új sávozás kezdőértéke.
 */
export function compDefaults(p: CompressorParams): Pick<CompressorParams, "amount" | "pct" | "attack" | "release" | "maxUp" | "floor"> {
  const hits = (q: (typeof COMP_PRESETS)[number]) =>
    (["attack", "release", "maxUp", "maxDown", "floor", "sidechain"] as const).filter((k) => Math.abs(q[k] - p[k]) < 0.05).length;
  const q = COMP_PRESETS.reduce((a, b) => (hits(b) > hits(a) ? b : a));
  return { ...q, pct: q.bands === p.bands ? [...q.pct] : compBandsPatch(p.bands).pct! };
}

const num = (v: unknown, d: number) => (typeof v === "number" && Number.isFinite(v) ? v : d);
const flag = (v: unknown, d: boolean) => (typeof v === "boolean" ? v : typeof v === "number" ? v !== 0 : d);
const row = (v: unknown, d: number[]) => (Array.isArray(v) && v.length === d.length && v.every((x) => typeof x === "number" && Number.isFinite(x)) ? (v as number[]).slice() : d);

/** A `state.compressor` (vagy a profil ugyanilyen része); a hiányzó vagy hibás mező a mostani értéket hagyja. */
export function parseCompressor(raw: unknown, prev: CompressorParams): CompressorParams {
  if (!raw || typeof raw !== "object") return prev;
  const m = raw as Record<string, unknown>;
  return {
    amount: num(m.amount, prev.amount),
    bands: num(m.bands, prev.bands),
    xover: row(m.xover, prev.xover),
    on: Array.isArray(m.on) && m.on.length === COMP_MAX_BANDS ? m.on.map((v, i) => flag(v, prev.on[i]!)) : prev.on,
    pct: row(m.pct, prev.pct),
    attack: num(m.attack, prev.attack),
    release: num(m.release, prev.release),
    maxUp: num(m.maxUp, prev.maxUp),
    maxDown: num(m.maxDown, prev.maxDown),
    floor: num(m.floor, prev.floor),
    sidechain: num(m.sidechain, prev.sidechain),
    match: flag(m.match, prev.match),
    compare: flag(m.compare, prev.compare),
  };
}

export type CompressorFields = Omit<Extract<ClientMessage, { type: "set_compressor" }>, "type">;
/** A módosítás üzenetmezői (és a profil ugyanilyen része): a kapcsolók 0 / 1-ként. Az A/B külön üzenet. */
export function compressorFields({ on, match, compare: _compare, ...rest }: CompressorPatch): CompressorFields {
  return { ...rest, ...(on && { on: on.map(Number) }), ...(match !== undefined && { match: Number(match) }) };
}

/** Van-e hallható hatás (a motor dynamics::isActive szabálya). */
export function compHasEffect(p: CompressorParams): boolean {
  return p.amount > 0 && p.on.slice(0, p.bands).some((v, i) => v && p.pct[i]! > 0);
}

/** A spektrumüzenet `cx` mezője, ha ép. */
export function readCompressorLive(raw: unknown): CompressorLive | null {
  if (!raw || typeof raw !== "object") return null;
  const m = raw as CompressorLive;
  const ok = [m.in, m.out, m.ref].every(Number.isFinite) && Array.isArray(m.gain) && Array.isArray(m.level) && m.gain.length > 0 && m.gain.length === m.level.length;
  return ok ? m : null;
}
