import fs from "node:fs";
import path from "node:path";
import { describe, expect, it } from "vitest";
import { THEME_OPTIONS } from "@/theme/themes";
import { SERIES_COUNT, SERIES_DASH, seriesColor, seriesToken } from "@/theme/chartSeries";

// A tényleges tokens.css-t olvassa be, és témánként összegyűjti a rá érvényes deklarációkat
// (ugyanaz a szelektorlogika, mint a böngészőben: :root = sötét alap, [data-theme$="-dark|-light"], [data-theme="<téma>"]).
const css = fs.readFileSync(path.resolve(__dirname, "../src/styles/tokens.css"), "utf8").replace(/\/\*[\s\S]*?\*\//g, "");

function tokensFor(theme: string): Record<string, string> {
  const mode = theme.endsWith("-light") ? "light" : "dark";
  const vars: Record<string, string> = {};
  for (const m of css.matchAll(/([^{}]+)\{([^{}]*)\}/g)) {
    const sels = m[1]!.split(",").map((s) => s.trim());
    const applies = sels.some(
      (s) =>
        (s === ":root" && mode === "dark") ||
        s === `:root[data-theme="${theme}"]` ||
        s === `:root[data-theme$="-${mode}"]` ||
        (s.startsWith(':root[data-theme^="') && theme.startsWith(s.match(/\^="([^"]+)"/)![1]!)),
    );
    if (!applies) continue;
    for (const d of m[2]!.matchAll(/(--[\w-]+)\s*:\s*([^;]+);/g)) vars[d[1]!] = d[2]!.trim();
  }
  return vars;
}

const lin = (c: number) => ((c /= 255) <= 0.04045 ? c / 12.92 : ((c + 0.055) / 1.055) ** 2.4);
function luminance(hex: string): number {
  const h = hex.replace("#", "");
  const [r, g, b] = [0, 2, 4].map((i) => parseInt(h.slice(i, i + 2), 16)) as [number, number, number];
  return 0.2126 * lin(r) + 0.7152 * lin(g) + 0.0722 * lin(b);
}
function contrast(a: string, b: string): number {
  const [hi, lo] = [luminance(a), luminance(b)].sort((p, q) => q - p) as [number, number];
  return (hi + 0.05) / (lo + 0.05);
}

describe("grafikon-adatpaletta (R20)", () => {
  it("mind a 10 témában van 6 szín, és mind ≥ 3:1 a grafikonháttéren és a panelen", () => {
    expect(THEME_OPTIONS).toHaveLength(10);
    for (const t of THEME_OPTIONS) {
      const v = tokensFor(t.id);
      for (const bg of ["--surface-0", "--surface-1"]) {
        for (let i = 1; i <= SERIES_COUNT; i++) {
          const c = v[`--series-${i}`];
          expect(c, `${t.id} --series-${i}`).toMatch(/^#[0-9a-f]{6}$/i);
          const r = contrast(c!, v[bg]!);
          expect(r, `${t.id} --series-${i} / ${bg} = ${r.toFixed(2)}`).toBeGreaterThanOrEqual(3);
        }
      }
    }
  });

  it("a hat szín egymástól páronként különbözik, és nem esik egybe a --ok / --danger színnel", () => {
    for (const t of THEME_OPTIONS) {
      const v = tokensFor(t.id);
      const cols = Array.from({ length: SERIES_COUNT }, (_, i) => v[`--series-${i + 1}`]!.toLowerCase());
      expect(new Set(cols).size).toBe(SERIES_COUNT);
      for (const c of cols) {
        expect(c).not.toBe(v["--ok"]!.toLowerCase());
        expect(c).not.toBe(v["--danger"]!.toLowerCase());
      }
    }
  });

  it("a vonalminták fajtánként különböznek, a mért görbe folytonos", () => {
    expect(SERIES_DASH.measured).toEqual([]);
    const keys = Object.values(SERIES_DASH).map((d) => d.join(","));
    expect(new Set(keys).size).toBe(keys.length);
  });

  it("a sorszám körbeér a 6. után, és a token nevét adja", () => {
    expect(seriesToken(0)).toBe("--series-1");
    expect(seriesToken(5)).toBe("--series-6");
    expect(seriesToken(6)).toBe("--series-1");
    expect(seriesToken(-3)).toBe("--series-1");
  });

  it("a seriesColor a dokumentum tokenjét olvassa, üresen a tartalékot adja", () => {
    document.documentElement.style.setProperty("--series-2", " #123456 ");
    expect(seriesColor(1)).toBe("#123456");
    document.documentElement.style.removeProperty("--series-2");
    expect(seriesColor(1, "#abcdef")).toBe("#abcdef");
  });
});
