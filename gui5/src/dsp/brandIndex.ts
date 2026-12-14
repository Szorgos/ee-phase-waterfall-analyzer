/**
 * Gyártó-képzés és szűrés az AutoEq-modellindexhez (J5 – Összevetés oldal).
 *
 * Az AutoEq indexében nincs külön gyártómező, csak a teljes modellnév (`name`).
 * Szabály (a tulajdonos/alterv 8a döntése): első szó, a többszavas gyártóknál a gyakori kétszavas
 * (vagy „&”-es háromszavas) előtag alapján. Ez heurisztika; a teljes lista kereshető marad.
 */
import { rawMeasurementAvailable, type IndexItemLike } from "@/dsp/rigMap";

/** Gyakori többszavas előtagok (kisbetűsre normalizálva, leghosszabbtól rövidebbig illesztve). */
const MULTI_WORD_PREFIXES: readonly string[] = [
  "dan clark audio",
  "bang & olufsen",
  "bowers & wilkins",
  "master & dynamic",
  "mr speakers",
  "64 audio",
  "alclair audio",
  "audio technica",
  "campfire audio",
  "custom art",
  "dan clark",
  "empire ears",
  "etymotic research",
  "fearless audio",
  "final audio",
  "fischer audio",
  "harman kardon",
  "jh audio",
  "kiwi ears",
  "meze audio",
  "noble audio",
  "periodic audio",
  "raal requisite",
  "status audio",
  "symphonium audio",
  "tin hifi",
  "ultimate ears",
  "unique melody",
  "vision ears",
  "westone audio",
  "zmf headphones",
];

/**
 * Gyártó kiemelése a modellnévből:
 * - ha egy ismert többszavas előtaggal kezdődik (szóhatáron), az az előtag lesz a gyártó;
 * - különben az első szó;
 * - üres bemenetre üres string.
 */
export function extractBrand(modelName: string): string {
  const clean = modelName.trim().replace(/\s+/g, " ");
  if (!clean) return "";
  const lower = clean.toLowerCase();

  for (const prefix of MULTI_WORD_PREFIXES) {
    if (lower === prefix) return clean;
    if (lower.startsWith(prefix + " ")) {
      return clean.slice(0, prefix.length);
    }
  }

  const sp = clean.indexOf(" ");
  return sp > 0 ? clean.slice(0, sp) : clean;
}

export interface BrandGroup<T extends IndexItemLike = IndexItemLike> {
  /** Megjelenített gyártónév (a leggyakoribb / első írásmód). */
  brand: string;
  /** Kisbetűs kulcs az egybevonáshoz. */
  key: string;
  items: T[];
}

/**
 * Gyártócsoportok képzése a nyers méréssel rendelkező index-elemekből.
 * A `crinacle` forrás elemei (ahol az AutoEq-ben nincs nyers CSV, `rawMeasurementAvailable === false`) kimaradnak.
 */
export function buildBrandIndex<T extends IndexItemLike>(
  items: readonly T[],
  onlyWithRaw = true
): BrandGroup<T>[] {
  const groups = new Map<string, BrandGroup<T>>();
  for (const item of items) {
    if (onlyWithRaw && !rawMeasurementAvailable(item)) continue;
    const brand = extractBrand(item.name);
    if (!brand) continue;
    const key = brand.toLowerCase();
    let grp = groups.get(key);
    if (!grp) {
      grp = { brand, key, items: [] };
      groups.set(key, grp);
    }
    grp.items.push(item);
  }
  const out = [...groups.values()];
  out.sort((a, b) => a.brand.localeCompare(b.brand, undefined, { sensitivity: "base" }));
  for (const g of out) {
    g.items.sort((a, b) => a.name.localeCompare(b.name, undefined, { sensitivity: "base" }));
  }
  return out;
}

/**
 * Modellek szűrése gyártókulcs és szabad szöveges keresés szerint (szóközökkel elválasztott szavak, ÉS-kapcsolat).
 */
export function filterBrandModels<T extends IndexItemLike>(
  groups: readonly BrandGroup<T>[],
  brandKey: string,
  query: string,
  limit = 80
): T[] {
  const terms = query
    .trim()
    .toLowerCase()
    .split(/\s+/)
    .filter(Boolean);

  const sourceGroups = brandKey ? groups.filter((g) => g.key === brandKey) : groups;
  const out: T[] = [];
  for (const g of sourceGroups) {
    for (const item of g.items) {
      if (terms.length > 0) {
        const hay = `${item.name} ${item.source}`.toLowerCase();
        if (!terms.every((term) => hay.includes(term))) continue;
      }
      out.push(item);
      if (out.length >= limit) return out;
    }
  }
  return out;
}
