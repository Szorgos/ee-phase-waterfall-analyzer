/**
 * A profilválasztók közös listaszabályai: típus (EQ, Convolver, EQ + Convolver) a profil tartalmából, sorrend a felület
 * nyelvén, betűfejlécek. Csak a megjelenítést rendezi, a mentett dokumentum sorrendje nem változik.
 */
import type { PresetEntry } from "@/dsp/presets";
import { isEqDisabledInProfile, profileHasConvolver } from "@/dsp/profileMiniCurve";

export type ProfileTypeId = "eq" | "conv" | "both";
export type ProfileTypeFilter = "all" | "eq" | "conv";

/** Az aktív (nem Off) EQ-sávok száma; kikapcsolt EQ-jú láncnál és szűrőprofilnál 0. */
export function profileBandCount(entry: PresetEntry): number {
  if (isEqDisabledInProfile(entry)) return 0;
  const count = (list: unknown) =>
    Array.isArray(list) ? list.filter((b: { type?: number } | null) => b && b.type !== 0).length : 0;
  return count(entry.bands) + (entry.eqSplit ? count(entry.bandsR) : 0);
}

/** A profil típusa kizárólag a tartalmából (szűrőfájl, sávok, teljes lánc), soha nem a nevéből. */
export function profileType(entry: PresetEntry): ProfileTypeId {
  if (!profileHasConvolver(entry)) return "eq";
  return profileBandCount(entry) > 0 ? "both" : "conv";
}

/** Az „EQ + Convolver” profil mindkét szűrőben benne van. */
export function profileMatchesFilter(entry: PresetEntry, filter: ProfileTypeFilter): boolean {
  if (filter === "all") return true;
  const type = profileType(entry);
  return type === "both" || type === filter;
}

const collators = new Map<string, Intl.Collator>();

function collatorOf(lang: string): Intl.Collator {
  let c = collators.get(lang);
  if (!c) {
    c = new Intl.Collator(lang, { numeric: true, sensitivity: "base" });
    collators.set(lang, c);
  }
  return c;
}

/** ABC a felület nyelvén, kis- és nagybetűtől függetlenül, a számok természetes sorrendben (2 a 10 előtt). */
export function sortProfileNames(names: readonly string[], lang: string): string[] {
  const c = collatorOf(lang);
  return [...names].sort((a, b) => c.compare(a, b) || (a < b ? -1 : a > b ? 1 : 0));
}

/** A név betűfejléce: a kezdőbetű (ékezet nélkül, ha a nyelv azonos betűnek rendezi), szám: „0–9”, egyéb jel: „#”. */
export function profileInitial(name: string, lang: string): string {
  const first = [...name.trim()][0] ?? "";
  if (/\p{N}/u.test(first)) return "0–9";
  if (!/\p{L}/u.test(first)) return "#";
  const upper = first.toLocaleUpperCase(lang);
  const plain = upper.normalize("NFD").replace(/\p{M}/gu, "");
  return plain && collatorOf(lang).compare(plain, upper) === 0 ? plain : upper;
}
