/**
 * G2 anyagtokenek (analog.css, `.aq-analog`): Titán / Grafit, Réz és dió, NAB- és pezsgőszínű orsó, számláló,
 * borostyán VU-számlap, bakelit és tányér. A valódi tokens.css + analog.css alapján, mind a 18 témán:
 * kontraszt (WCAG 2.1: szöveg ≥ 4,5:1, jelző és tű ≥ 3,0:1), a Fém világos témán Titán, sötéten Grafit, és az
 * Alacsony grafika csak a díszítést veszi el (a szöveg- és felületszínek nem változnak).
 */
import fs from "node:fs";
import path from "node:path";
import { describe, expect, it } from "vitest";
import { THEME_OPTIONS } from "@/theme/themes";

const strip = (f: string) =>
  fs.readFileSync(path.resolve(__dirname, f), "utf8").replace(/\/\*[\s\S]*?\*\//g, "");
const CSS = `${strip("../src/styles/tokens.css")}\n${strip("../src/styles/analog.css")}`;

interface Block {
  sels: string[];
  decls: Array<[string, string]>;
}
const BLOCKS: Block[] = [...CSS.matchAll(/([^{}]+)\{([^{}]*)\}/g)].map((m) => ({
  sels: m[1]!.split(",").map((s) => s.trim()),
  decls: [...m[2]!.matchAll(/(--[\w-]+)\s*:\s*([^;]+);/g)].map((d) => [d[1]!, d[2]!.trim()] as [string, string]),
}));

/**
 * A `.aq-analog` elemen érvényes változók egy témán. A gyökér (`:root…`) értékeit az elem örökli, a saját
 * (`… .aq-analog`) deklarációi felülírják őket; a saját blokkok között a nagyobb specificitású (téma- és
 * grafikaváltozat) a későbbi, ahogy a böngészőben. A `var()` hivatkozások az elem változói szerint oldódnak fel.
 */
function analogVars(theme: string, gfx: "full" | "low"): Record<string, string> {
  const mode = theme.endsWith("-light") ? "light" : "dark";
  const rootSel = (s: string) =>
    s === ":root" || s === `:root[data-theme="${theme}"]` || s === `:root[data-theme$="-${mode}"]` || (gfx === "low" && s === ':root[data-gfx="low"]');
  const own0 = (s: string) => s === ".aq-analog";
  const own1 = (s: string) =>
    s === `:root[data-theme$="-${mode}"] .aq-analog` ||
    s === `:root[data-theme="${theme}"] .aq-analog` ||
    (gfx === "low" && s === ':root[data-gfx="low"] .aq-analog');
  const vars: Record<string, string> = {};
  for (const pass of [rootSel, own0, own1]) {
    for (const b of BLOCKS) if (b.sels.some(pass)) for (const [k, v] of b.decls) vars[k] = v;
  }
  return vars;
}

function resolve(vars: Record<string, string>, name: string, depth = 0): string {
  const raw = vars[name];
  if (raw === undefined) throw new Error(`nincs ilyen változó: ${name}`);
  if (depth > 10) throw new Error(`körkörös hivatkozás: ${name}`);
  const m = /^var\((--[\w-]+)\)$/.exec(raw);
  return m ? resolve(vars, m[1]!, depth + 1) : raw.toLowerCase();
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

const TEXT = 4.5;
const MARK = 3.0;
const METAL_PLATES = ["--an-metal-plate-hi", "--an-metal-plate", "--an-metal-plate-mid", "--an-metal-plate-lo"];
const CU_PLATES = ["--an-cu-plate-hi", "--an-cu-plate", "--an-cu-plate-mid", "--an-cu-plate-lo"];

const PAIRS: ReadonlyArray<readonly [string, string, string, number]> = [
  ...METAL_PLATES.flatMap((p) => [
    [`Fém felirat / ${p}`, "--an-metal-ink", p, TEXT] as const,
    [`Fém másodlagos felirat / ${p}`, "--an-metal-ink-2", p, TEXT] as const,
  ]),
  ...CU_PLATES.flatMap((p) => [
    [`Réz felirat / ${p}`, "--an-cu-ink", p, TEXT] as const,
    [`Réz másodlagos felirat / ${p}`, "--an-cu-ink-2", p, TEXT] as const,
    [`Réz kiemelés / ${p}`, "--an-cu-accent", p, TEXT] as const,
  ]),
  ["Számláló számjegy", "--an-counter-ink", "--an-counter-digit", TEXT],
  ["Számláló felirat", "--an-counter-label", "--an-counter-bg", TEXT],
  ["NAB-orsó felirat / világos", "--an-nab-ink", "--an-nab-flange-1", TEXT],
  ["NAB-orsó felirat / sötét", "--an-nab-ink", "--an-nab-flange-2", TEXT],
  ["Pezsgő orsó felirat / világos", "--an-champ-ink", "--an-champ-flange-1", TEXT],
  ["Pezsgő orsó felirat / sötét", "--an-champ-ink", "--an-champ-flange-2", TEXT],
  ["Borostyán VU skála / közép", "--an-amber-ink", "--an-amber-face-1", TEXT],
  ["Borostyán VU skála / széle", "--an-amber-ink", "--an-amber-face-2", TEXT],
  ["Borostyán VU felirat / közép", "--an-amber-ink-2", "--an-amber-face-1", TEXT],
  ["Borostyán VU felirat / széle", "--an-amber-ink-2", "--an-amber-face-2", TEXT],
  ["Borostyán VU piros szám / közép", "--an-amber-red", "--an-amber-face-1", TEXT],
  ["Borostyán VU piros szám / széle", "--an-amber-red", "--an-amber-face-2", TEXT],
  ["Borostyán VU tű / közép", "--an-amber-needle", "--an-amber-face-1", MARK],
  ["Borostyán VU tű / széle", "--an-amber-needle", "--an-amber-face-2", MARK],
  ["Borostyán VU tűhegy / közép", "--an-amber-needle-tip", "--an-amber-face-1", MARK],
  ["Borostyán VU tűhegy / széle", "--an-amber-needle-tip", "--an-amber-face-2", MARK],
  ["Borostyán VU tengelyfelirat", "--an-amber-pivot-ink", "--an-amber-pivot", TEXT],
  ["Borostyán VU csúcslámpa / foglalat", "--an-amber-peak-on", "--an-amber-socket", MARK],
  ["Borostyán VU csúcslámpa ég / nem ég", "--an-amber-peak-on", "--an-amber-peak-off", MARK],
  ["Lemezcímke felirat", "--an-vinyl-label-ink", "--an-vinyl-label", TEXT],
  ["Stroboszkóp-pötty / alátét", "--an-strobe-dot", "--an-platter-mat", MARK],
  // G3: a Vonalas VU-mérő csak a téma tokenjeiből színez (számlap: --surface-1, takarósáv: --surface-2)
  ["Vonalas VU skálaszám", "--ink", "--surface-1", TEXT],
  ["Vonalas VU felirat (VU, csatorna, Csúcs, %)", "--ink-muted", "--surface-1", TEXT],
  // a 0…+3 VU íve és jelei --danger (jelzés); a számuk --ink, mert a --danger szövegként nem minden témán ≥ 4,5:1
  ["Vonalas VU piros ív és jel (0…+3)", "--danger", "--surface-1", MARK],
  ["Vonalas VU tű", "--accent-text", "--surface-1", MARK],
  ["Vonalas VU referenciafelirat / takarósáv", "--ink-muted", "--surface-2", TEXT],
  // G4 orsós magnó: a fejtakaró gravírozása (Fém: --an-metal-ink, Fa: --an-cu-accent) a takaró színátmenetén
  ...["1", "2", "3"].flatMap((k) => [
    [`Fém fejtakaró felirat / --an-metal-shield-${k}`, "--an-metal-ink", `--an-metal-shield-${k}`, TEXT] as const,
    [`Réz fejtakaró felirat / --an-cu-shield-${k}`, "--an-cu-accent", `--an-cu-shield-${k}`, TEXT] as const,
  ]),
  // a Vonalas magnó: számlálójegy az ablakban, számlálófelirat a dobozon, orsó- és sebességfelirat
  ["Vonalas számlálójegy", "--ink", "--surface-0", TEXT],
  ["Vonalas számlálófelirat", "--ink-muted", "--surface-2", TEXT],
  ["Vonalas orsó- és sebességfelirat", "--ink-muted", "--surface-1", TEXT],
  // G5 lemezjátszó: a fordulatszám gravírozása az előlap minden színátmenet-pontján (Fém: --an-metal-ink-2,
  // Fa: --an-cu-ink-2, Vonalas: --ink-muted), a címke szövege (cím, előadó, „AQULIFY”) a címkén, a futáslámpa
  ...METAL_PLATES.map((p) => [`Lemezjátszó fordulatszám, Fém / ${p}`, "--an-metal-ink-2", p, TEXT] as const),
  ...CU_PLATES.map((p) => [`Lemezjátszó fordulatszám, Fa / ${p}`, "--an-cu-ink-2", p, TEXT] as const),
  ["Lemezjátszó fordulatszám, Vonalas", "--ink-muted", "--surface-1", TEXT],
  ["Lemezjátszó címkeszöveg, Fém / Fa", "--an-vinyl-label-ink", "--an-vinyl-label", TEXT],
  ["Lemezjátszó címkeszöveg, Vonalas", "--ink", "--surface-2", TEXT],
  ["Lemezjátszó stroboszkóp-pötty, Vonalas / alátét", "--ink-subtle", "--surface-1", MARK],
  ["Lemezjátszó tű, Vonalas / lemez", "--accent-text", "--surface-3", MARK],
  // G6: a magnó szalagja az előlapon és a tálcán (Fém: Titán sötét barna, Grafit világosabb barna; Fa: réz előlap)
  ...[...METAL_PLATES, "--an-metal-trough"].map((p) => [`Magnó szalag, Fém / ${p}`, "--an-metal-ribbon", p, MARK] as const),
  ...[...CU_PLATES, "--an-cu-trough"].map((p) => [`Magnó szalag, Fa / ${p}`, "--an-cu-ribbon", p, MARK] as const),
];

/**
 * G6: a magnó sebességlámpáinak foglalata (sötét kör, világos peremmel). A foglalat akkor látszik, ha a pereme
 * vagy a kitöltése legalább 3:1-es az előlap minden színátmenet-pontján: sötét előlapon a perem, világoson a kitöltés.
 */
const SOCKETS: ReadonlyArray<readonly [string, string, string, readonly string[]]> = [
  ["Fém", "--an-steel-core", "--an-steel-mark", METAL_PLATES],
  ["Fa", "--an-steel-core", "--an-cu-screw", CU_PLATES],
];

describe("G2 anyagtokenek: kontraszt mind a 18 témán, teljes és alacsony grafikával", () => {
  it(`18 téma × ${PAIRS.length} pár × 2 grafikai mód, 0 hiba (szöveg ≥ 4,5:1, jelző ≥ 3,0:1)`, () => {
    expect(THEME_OPTIONS).toHaveLength(18);
    let checked = 0;
    for (const theme of THEME_OPTIONS) {
      for (const gfx of ["full", "low"] as const) {
        const vars = analogVars(theme.id, gfx);
        for (const [label, fg, bg, min] of PAIRS) {
          const cFg = resolve(vars, fg);
          const cBg = resolve(vars, bg);
          expect(cFg, `${theme.id} ${fg}`).toMatch(/^#[0-9a-f]{6}$/);
          expect(cBg, `${theme.id} ${bg}`).toMatch(/^#[0-9a-f]{6}$/);
          const r = contrast(cFg, cBg);
          expect(r, `${theme.id}/${gfx} ${label} (${fg}/${bg} = ${r.toFixed(2)})`).toBeGreaterThanOrEqual(min);
          checked++;
        }
      }
    }
    expect(checked).toBe(18 * PAIRS.length * 2);
  });

  it("G6: a magnó sebességlámpáinak foglalata minden témán ≥ 3:1 az előlaphoz képest (perem vagy kitöltés)", () => {
    for (const theme of THEME_OPTIONS) {
      const vars = analogVars(theme.id, "full");
      for (const [label, fill, ring, plates] of SOCKETS) {
        for (const p of plates) {
          const bg = resolve(vars, p);
          const best = Math.max(contrast(resolve(vars, fill), bg), contrast(resolve(vars, ring), bg));
          expect(best, `${theme.id} ${label} foglalat / ${p} = ${best.toFixed(2)}`).toBeGreaterThanOrEqual(MARK);
        }
      }
    }
  });

  it("a Fém világos témán Titán, sötét témán Grafit (minden --an-metal-* token)", () => {
    const metal = Object.keys(analogVars("obsidian-dark", "full")).filter((k) => k.startsWith("--an-metal-"));
    expect(metal.length).toBeGreaterThanOrEqual(19);
    for (const theme of THEME_OPTIONS) {
      const vars = analogVars(theme.id, "full");
      const fam = theme.id.endsWith("-light") ? "ti" : "gr";
      for (const k of metal) {
        expect(resolve(vars, k), `${theme.id} ${k}`).toBe(resolve(vars, k.replace("--an-metal-", `--an-${fam}-`)));
      }
    }
    // a két anyag tényleg más (nem ugyanaz a szín két néven)
    const d = analogVars("studio-dark", "full");
    const l = analogVars("studio-light", "full");
    expect(resolve(d, "--an-metal-plate")).not.toBe(resolve(l, "--an-metal-plate"));
    expect(luminance(resolve(l, "--an-metal-plate"))).toBeGreaterThan(luminance(resolve(d, "--an-metal-plate")));
  });

  it("Alacsony grafika: az árnyék, a fény, az üveg és a csiszolt / erezett minta átlátszó, minden más változatlan", () => {
    const fx = [
      "--an-fx-shadow",
      "--an-fx-shadow-soft",
      "--an-fx-sheen",
      "--an-fx-sheen-dark",
      "--an-fx-glass",
      "--an-metal-hair",
      "--an-metal-hair-dark",
      "--an-cu-hair",
      "--an-cu-hair-dark",
      "--an-walnut-grain-dark",
      "--an-walnut-grain-light",
    ];
    for (const theme of THEME_OPTIONS) {
      const full = analogVars(theme.id, "full");
      const low = analogVars(theme.id, "low");
      for (const k of fx) {
        expect(resolve(full, k), `${theme.id} ${k} teljes`).not.toBe("transparent");
        expect(resolve(low, k), `${theme.id} ${k} alacsony`).toBe("transparent");
      }
      const anKeys = Object.keys(full).filter((k) => k.startsWith("--an-") && !fx.includes(k));
      for (const k of anKeys) expect(resolve(low, k), `${theme.id} ${k}`).toBe(resolve(full, k));
    }
    // az .an-fx osztályú díszítőelemek alacsony grafikán nem rajzolódnak ki
    expect(CSS).toMatch(/:root\[data-gfx="low"\] \.aq-analog \.an-fx\s*\{\s*display:\s*none;/);
  });

  it("a beégetett színek csak itt, a .aq-analog tokenjeiben vannak (a rajzok változót használnak)", () => {
    const vars = analogVars("obsidian-dark", "full");
    const prefixes = ["ti", "gr", "cu", "walnut", "nab", "champ", "counter", "amber", "vinyl", "platter", "tape", "steel", "head", "pinch", "arm", "dial", "base-mark", "lamp-socket"];
    for (const p of prefixes) {
      expect(Object.keys(vars).some((k) => k.startsWith(`--an-${p}`)), `--an-${p}-*`).toBe(true);
    }
  });
});
