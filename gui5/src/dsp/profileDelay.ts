/**
 * A profillal jött csatornakésleltetés visszavétele: ha egy profil késleltetést hozott, a következő, késleltetés nélküli
 * profilnál az jön vissza, ami a betöltése előtt volt. A kézzel állított érték marad. Ugyanez a szabály a motorban
 * (`include/auto_profile.hpp`, settleProfileDelay): a láncos és az automatikus váltást az végzi, a többit a felület.
 */
import type { PresetEntry } from "@/dsp/presets";
import type { OutstageParams } from "@/ws/protocol";

type Rest = Pick<OutstageParams, "gainL" | "gainR" | "invertL" | "invertR" | "dither">;
export interface ProfileDelayMemory extends Rest {
  /** Be volt-e kapcsolva a Csatornák modul. */
  on: boolean;
  before: [number, number];
  /** Amit a profil hozott. */
  applied: [number, number];
}
export interface OutstageNow {
  on: boolean;
  outstage: OutstageParams;
}

const KEY = "aq5.profileDelay";
/** A motor a `state`-ben két tizedesre kerekít. */
const SAME_MS = 0.011;
const close = (a: number, b: number) => Math.abs(a - b) <= SAME_MS;

/** A lánc nélküli profil késleltetése; null: nincs, vagy 0. (A láncosban a Csatornák modul a láncé.) */
export function presetDelay(p: PresetEntry | undefined): [number, number] | null {
  if (!p || p.chain) return null;
  const ms = (v: unknown) => (Number.isFinite(Number(v)) ? Math.max(0, Math.min(50, Number(v))) : 0);
  const d: [number, number] = [ms(p.delayLMs), ms(p.delayRMs)];
  return d[0] > 0 || d[1] > 0 ? d : null;
}

const rest = (o: OutstageParams): Rest => ({
  gainL: o.gainL, gainR: o.gainR, invertL: o.invertL, invertR: o.invertR, dither: o.dither,
});

export function delayFromProfile(m: ProfileDelayMemory | null, o: OutstageParams): boolean {
  return m !== null && close(o.delayL, m.applied[0]) && close(o.delayR, m.applied[1]);
}

/** Késleltetést hozó profil: a betöltése előtti állapot (ha az előző profilé szólt, akkor az azelőtti marad). */
export function rememberDelay(m: ProfileDelayMemory | null, now: OutstageNow, applied: [number, number]): ProfileDelayMemory {
  return m && delayFromProfile(m, now.outstage)
    ? { ...m, applied }
    : { ...rest(now.outstage), on: now.on, before: [now.outstage.delayL, now.outstage.delayR], applied };
}

/** Késleltetés nélküli profil: mit kell visszaállítani; null: semmit (nem profil hozta, vagy kézzel átállították). */
export function delayToRestore(m: ProfileDelayMemory | null, now: OutstageNow): { delayL: number; delayR: number; turnOff: boolean } | null {
  if (!m || !delayFromProfile(m, now.outstage)) return null;
  const r = rest(now.outstage);
  const same = (Object.keys(r) as Array<keyof Rest>).every((k) => r[k] === m[k]);
  return { delayL: m.before[0], delayR: m.before[1], turnOff: now.on && !m.on && same };
}

export function readDelayMemory(): ProfileDelayMemory | null {
  try {
    const m = JSON.parse(localStorage.getItem(KEY) ?? "null") as ProfileDelayMemory | null;
    const pair = (v: unknown) => Array.isArray(v) && v.length === 2 && v.every((x) => typeof x === "number" && Number.isFinite(x));
    return m && typeof m.on === "boolean" && pair(m.before) && pair(m.applied) ? m : null;
  } catch {
    return null;
  }
}

export function writeDelayMemory(m: ProfileDelayMemory | null): void {
  try {
    if (m) localStorage.setItem(KEY, JSON.stringify(m));
    else localStorage.removeItem(KEY);
  } catch {
    // tároló nélkül nincs mit visszaállítani: a késleltetés marad, és a Csatornák sora mutatja
  }
}
