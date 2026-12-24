// A szintet mutató színskála (spektrogram, vízesés). Mindkét skála világossága végig egy irányba változik, ezért
// szürkeárnyalatban és színtévesztéssel is olvasható; ezt teszt őrzi (tests/spektrogram.test.tsx).

import { mixHex } from "@/theme/chartSeries";

/** „tea” (alap): egyetlen meleg barna árnyalat, a téma világosságához igazodó iránnyal. „multi”: színes, minden témán ugyanaz. */
export type HeatScale = "tea" | "multi";
export const HEAT_SCALES: readonly HeatScale[] = ["tea", "multi"];

/**
 * A „Tea” állomásai a halktól a hangosig: világos témán krémszíntől sötétbarnáig, sötét témán a mélybarnától krémszínig, így a
 * halk rész mindig a háttérhez van közel. Saját skála, OKLCH térben számolva (színezet 45–80°, a réznél a legtelítettebb),
 * minden lépésben egy irányba változó világossággal.
 */
export const TEA_STOPS: Readonly<Record<"light" | "dark", readonly string[]>> = {
  light: [
    "#f4ece0",
    "#efdac2",
    "#ecc8a5",
    "#dea677",
    "#d08349",
    "#ae5f29",
    "#8b3c00",
    "#54260d",
    "#21110a",
  ],
  dark: [
    "#140e0a",
    "#301a0d",
    "#4f260f",
    "#753b16",
    "#9d521c",
    "#be763b",
    "#df9c5a",
    "#edc698",
    "#fdeed6",
  ],
};

/**
 * A többszínű skála állomásai, a halktól a hangosig: sötétlila, kék, zöldeskék, zöld, sárga, világos. Saját skála: OKLCH
 * térben egyenletesen növekvő világossággal számolva (0,17-től 0,93-ig), az sRGB-be férő legnagyobb telítettséggel. Nem
 * szivárvány: a sárga a zöldnél, a zöld a kéknél mindig világosabb.
 */
export const HEAT_STOPS: readonly string[] = [
  "#14022f",
  "#250369",
  "#10289e",
  "#015d8a",
  "#0a8282",
  "#08a961",
  "#90bd00",
  "#ecc60b",
  "#fee3c5",
];

export const HEAT_STEPS = 96;

/**
 * A felületre rajzolt élek árnyéka és fénye skálánként (a mért vízesés szeletvonalai): sötét, illetve világos felületen ezek felé
 * tolódik az él színe. A skála saját színvilágából valók, soha nem feketék.
 */
export const HEAT_EDGE: Readonly<Record<HeatScale, { dark: string; light: string }>> = {
  tea: { dark: "#54260d", light: "#edc698" },
  multi: { dark: "#1b1f4b", light: "#fee3c5" },
};

/** Világos-e a téma: a rajz hátterének fénysűrűsége dönt, így új témánál sem kell névlista. */
function isLight(bg: string): boolean {
  const m = /^#([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})$/i.exec(bg.trim());
  if (!m) return false;
  const [r, g, b] = m.slice(1).map((v) => (parseInt(v, 16) / 255) ** 2.2) as [number, number, number];
  return 0.2126 * r + 0.7152 * g + 0.0722 * b > 0.2;
}

/** A skála `n` színe a leghalkabbtól a leghangosabbig; `theme.bg` a rajz háttere. */
export function heatColors(scale: HeatScale, theme: { bg: string }, n = HEAT_STEPS): string[] {
  const stops = scale === "multi" ? HEAT_STOPS : TEA_STOPS[isLight(theme.bg) ? "light" : "dark"];
  return Array.from({ length: n }, (_, i) => {
    const p = (i / (n - 1)) * (stops.length - 1);
    const k = Math.min(stops.length - 2, Math.floor(p));
    return mixHex(stops[k]!, stops[k + 1]!, p - k);
  });
}
