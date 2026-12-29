/**
 * Bal–jobb igazítás a hallgatóhely méréséből: mikor kérdezzen a felület, és mit állítson a kimeneti fokozaton. Csak számolás.
 * Előjelek a motoréi (`measurement_session.hpp`, appendPointLr): a késés pozitív, ha a jobb érkezik később; a szint pozitív, ha a
 * jobb a hangosabb. A szabály: a korábban érkező oldal késik, a hangosabb halkul; erősítés soha nincs.
 */
import type { LrPolarityLevel, MeasurementPointSummary, VerifyPointSummary } from "@/ws/protocol";

/** Minden küszöb egy helyen (becslések, amíg ismételt mérésből nincs szórásadat). */
export const LR_ALIGN_LIMITS = {
  /** Ennyi késésnél (ms) kérdez: kb. 5 cm-es oldalirányú mikrofonhibának felel meg. */
  askDelayMs: 0.15,
  /** Ennyi szintkülönbségnél (dB) kérdez. */
  askLevelDb: 0.7,
  /** Efölött nem ajánl: valószínűbb a hibás bekötés, a rossz mikrofonhely vagy egy elállított hangerő. */
  maxDelayMs: 3,
  maxLevelDb: 6,
  /** Ennél zajosabb mérésből nem ajánl. */
  minSnrDb: 20,
} as const;

/** A motor a `state`-ben két tizedesre kerekít. */
const SAME = 0.011;

export interface LrNumbers {
  delayMs: number;
  levelDb: number;
  polarityDiffers: boolean;
}

/** A kimeneti fokozat négy értéke, amit az igazítás állít. */
export interface LrOutputs {
  delayL: number;
  delayR: number;
  gainL: number;
  gainR: number;
}

/** Egy pont saját bal–jobb számai; `null`: régebbi motor, egycsatornás mérés, vagy a hallgatóhely pontja már nincs meg. */
export function pointLr(p: MeasurementPointSummary | VerifyPointSummary | undefined): LrNumbers | null {
  const d = p?.lr_delay_ms;
  const l = p?.lr_level_diff_db;
  if (typeof d !== "number" || typeof l !== "number" || !Number.isFinite(d) || !Number.isFinite(l)) return null;
  return { delayMs: d, levelDb: l, polarityDiffers: p?.lr_polarity_differs === true };
}

export type LrNoReason = "noise" | "wiring" | "delay" | "level";
export type LrJudgement =
  | { kind: "even" }
  /** Csak az a rész igaz, ami eléri a küszöböt: a kérdés és a beállítás is csak arról szól. */
  | { kind: "ask"; delay: boolean; level: boolean }
  | { kind: "no"; reason: LrNoReason };

/** `polarity`: a motor kétjelű ellenőrzése; ha nincs (IR nélküli mérés), a pont saját jelzése dönt. */
export function judgeLr(n: LrNumbers, snrDb: number, polarity: LrPolarityLevel | null): LrJudgement {
  const L = LR_ALIGN_LIMITS;
  if (!(snrDb >= L.minSnrDb)) return { kind: "no", reason: "noise" };
  if (polarity ? polarity === "both" || polarity === "broadband_only" : n.polarityDiffers) return { kind: "no", reason: "wiring" };
  const d = Math.abs(n.delayMs);
  const l = Math.abs(n.levelDb);
  if (d > L.maxDelayMs) return { kind: "no", reason: "delay" };
  if (l > L.maxLevelDb) return { kind: "no", reason: "level" };
  const delay = d >= L.askDelayMs;
  const level = l >= L.askLevelDb;
  return delay || level ? { kind: "ask", delay, level } : { kind: "even" };
}

const abs2 = (v: number) => Math.round(Math.abs(v) * 100) / 100;

/** A beállítandó értékek. A nem kért rész a `base`-é marad; a kért rész felülírja a régit (a mérés a nyers különbséget adja). */
export function lrOutputs(n: LrNumbers, part: { delay: boolean; level: boolean }, base: LrOutputs): LrOutputs {
  const out = { ...base };
  if (part.delay) {
    out.delayL = n.delayMs > 0 ? abs2(n.delayMs) : 0;
    out.delayR = n.delayMs < 0 ? abs2(n.delayMs) : 0;
  }
  if (part.level) {
    out.gainL = n.levelDb < 0 ? -abs2(n.levelDb) : 0;
    out.gainR = n.levelDb > 0 ? -abs2(n.levelDb) : 0;
  }
  return out;
}

export function sameOutputs(a: LrOutputs, b: LrOutputs): boolean {
  return (["delayL", "delayR", "gainL", "gainR"] as const).every((k) => Math.abs(a[k] - b[k]) <= SAME);
}

/** Mekkora mért különbséget egyenlít ki egy beállítás (a mérés előjeleivel): egyező számnál a kettő kioltja egymást. */
export function compensates(o: LrOutputs): { delayMs: number; levelDb: number } {
  return { delayMs: o.delayL - o.delayR, levelDb: o.gainL - o.gainR };
}

/** Megfelel-e a szóló beállítás a mérésnek: a maradék mindkét része a kérdezési küszöb alatt van. */
export function fitsMeasurement(o: LrOutputs, n: LrNumbers): boolean {
  const c = compensates(o);
  return (
    Math.abs(c.delayMs - n.delayMs) < LR_ALIGN_LIMITS.askDelayMs && Math.abs(c.levelDb - n.levelDb) < LR_ALIGN_LIMITS.askLevelDb
  );
}

export type LrSide = "left" | "right";
/**
 * Egy különbség szavakba öntése: melyik oldal szól később és melyik halkabban. `null`: abban a részben nincs mit mondani.
 * A `same` / `cross` a mondat alakját dönti el (egy oldal vagy a kettő külön).
 */
export function lrWording(delayMs: number, levelDb: number, part: { delay: boolean; level: boolean }) {
  const late: LrSide = delayMs > 0 ? "right" : "left";
  const quiet: LrSide = levelDb < 0 ? "right" : "left";
  const form = part.delay && part.level ? (late === quiet ? "same" : "cross") : part.delay ? "delay" : "level";
  return { form, first: form === "level" ? quiet : late, second: quiet } as const;
}
export const otherSide = (s: LrSide): LrSide => (s === "left" ? "right" : "left");