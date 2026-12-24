// A szintet mutató színskála (spektrogram, vízesés). Mindkét skála világossága végig egy irányba változik, ezért
// szürkeárnyalatban és színtévesztéssel is olvasható; ezt teszt őrzi (tests/spektrogram.test.tsx).

import { mixHex } from "@/theme/chartSeries";

/** „multi”: többszínű, minden témán ugyanaz. „mono”: a téma hátterétől az első adatszínen át a szöveg színéig. */
export type HeatScale = "multi" | "mono";
export const HEAT_SCALES: readonly HeatScale[] = ["multi", "mono"];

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

/** A skála `n` színe a leghalkabbtól a leghangosabbig. Az egyszínű a téma kiolvasott színeiből áll. */
export function heatColors(scale: HeatScale, theme: { bg: string; strong: string; series: readonly string[] }, n = HEAT_STEPS): string[] {
  const stops: ReadonlyArray<readonly [number, string]> =
    scale === "multi"
      ? HEAT_STOPS.map((c, i) => [i / (HEAT_STOPS.length - 1), c] as const)
      : [
          [0, theme.bg],
          [0.6, theme.series[0]!],
          [1, theme.strong],
        ];
  return Array.from({ length: n }, (_, i) => {
    const p = i / (n - 1);
    const k = Math.min(
      stops.length - 2,
      Math.max(
        0,
        stops.findIndex(([at]) => at >= p) - 1
      )
    );
    const [a, ca] = stops[k]!;
    const [b, cb] = stops[k + 1]!;
    return mixHex(ca, cb, Math.max(0, Math.min(1, (p - a) / (b - a))));
  });
}
