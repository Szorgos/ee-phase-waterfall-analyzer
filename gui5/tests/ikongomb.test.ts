// Ikongombok (2026-12-18): a Tailwind-segédosztályok rétegben (@layer) vannak, az .aq-btn rétegen kívül, ezért a
// `p-0` magától nem győzne az .aq-btn 11 px-es belső margója ellen, és a keskeny ikongombban az ikon 0 px-re nyomódna.
// A jsdom a rétegeket nem kezeli, ezért itt a forrás CSS-ben ellenőrizzük a szabályt: rétegen kívül van, az .aq-btn
// után áll, és erősebb nála. A valódi kirajzolást az élő próba nézte (jelentés: „Ikongombok”).
import fs from "node:fs";
import path from "node:path";
import { describe, expect, it } from "vitest";

const src = fs.readFileSync(path.resolve(process.cwd(), "src/styles/app.css"), "utf8").replace(/\/\*[\s\S]*?\*\//g, "");

/** A `sel {` szabály kezdete és törzse; a mélység 0, ha a szabály semmilyen blokkban (@layer, @media) nincs benne. */
function findRule(sel: string): { at: number; body: string; depth: number } | null {
  const re = new RegExp(`(^|[}\\s])${sel.replace(/[.*+?^${}()|[\]\\]/g, "\\$&")}\\s*\\{`, "g");
  const m = re.exec(src);
  if (!m) return null;
  const open = src.indexOf("{", m.index + m[1].length);
  const at = m.index + m[1].length;
  let depth = 0;
  for (let i = 0; i < at; i++) {
    if (src[i] === "{") depth++;
    else if (src[i] === "}") depth--;
  }
  return { at, body: src.slice(open + 1, src.indexOf("}", open)), depth };
}

const walk = (dir: string): string[] =>
  fs.readdirSync(dir, { withFileTypes: true }).flatMap((e) => {
    const p = path.join(dir, e.name);
    return e.isDirectory() ? walk(p) : /\.tsx?$/.test(e.name) ? [p] : [];
  });

describe("ikongombok: az .aq-btn + p-0 belső margó nélkül", () => {
  it("egyetlen, rétegen kívüli `.aq-btn.p-0 { padding: 0 }` szabály van, az .aq-btn után", () => {
    const base = findRule(".aq-btn");
    const icon = findRule(".aq-btn.p-0");
    expect(base).not.toBeNull();
    expect(icon).not.toBeNull();
    expect(base!.body).toMatch(/padding:\s*0 11px/);
    expect(icon!.body).toMatch(/(^|;|\s)padding:\s*0\s*;?\s*$/);
    // rétegen és egyéb blokkon kívül: különben a rétegen kívüli .aq-btn győzne
    expect(icon!.depth).toBe(0);
    expect(base!.depth).toBe(0);
    expect(icon!.at).toBeGreaterThan(base!.at);
    // a B1-es külön osztály megszűnt: egy szabály, nem kettő
    expect(src).not.toContain("aq-btn-icon");
  });

  it("a fejléc gép- és nyelvválasztója pirula, ugyanakkora, mint a Motor-jelző (`.aq-select.rounded-full`)", () => {
    const base = findRule(".aq-select");
    const pill = findRule(".aq-select.rounded-full");
    expect(base).not.toBeNull();
    expect(pill).not.toBeNull();
    // a segédosztály magától veszítene: a szabály rétegen kívül, az .aq-select után van
    expect(pill!.depth).toBe(0);
    expect(pill!.at).toBeGreaterThan(base!.at);
    expect(pill!.body).toMatch(/border-radius:\s*9999px/);
    // a magasság: az .aq-select is 30 px (a --aq-select-h változóból), így a h-[30px] és a jelző 30 px-e egyezik
    expect(base!.body).toMatch(/--aq-select-h:\s*30px/);
    expect(base!.body).toMatch(/(^|\s)height:\s*var\(--aq-select-h\)/);

    const tsx = fs.readFileSync(path.resolve(process.cwd(), "src/components/TopRightControls.tsx"), "utf8");
    const cls = (marker: string) => {
      const m = tsx.match(new RegExp(`className="([^"]*\\b${marker}\\b[^"]*)"`));
      expect(m, marker).not.toBeNull();
      return m![1].split(/\s+/);
    };
    for (const sel of ["e2-target-select", "e2-lang-select"]) {
      const c = cls(sel);
      expect(c).toEqual(expect.arrayContaining(["aq-select", "rounded-full", "h-[30px]"]));
    }
    expect(cls("e2-engine-badge")).toEqual(expect.arrayContaining(["rounded-full", "h-[30px]"]));
  });

  it("minden .aq-select saját rajzolású (2026-12-20-tól az alapszabályban); a pirula csak a sarkot és a belső margót adja", () => {
    const base = findRule(".aq-select")!;
    const pill = findRule(".aq-select.rounded-full")!;
    // az appearance:none, a fix magasság és a témaszínű nyíl az alapban van (részletek: kapszula-select.test.ts)
    expect(base.body).toMatch(/(^|[;\s])appearance:\s*none/);
    expect(base.body).toMatch(/-webkit-appearance:\s*none/);
    expect(base.body).toMatch(/background-image:\s*linear-gradient\([\s\S]*var\(--ink-muted\)/);
    expect(base.body).not.toMatch(/url\(/);
    // a pirula nem ír felül magasságot vagy rajzolást: egyetlen forrás van
    expect(pill.body).not.toMatch(/height|appearance|background/);
    // héberül a nyíl a másik oldalon
    expect(src).toMatch(/:root\[dir="rtl"\] \.aq-select\s*\{[^}]*background-position/);
    // a pirulaváltozat csak a fejléc két választóján van
    let n = 0;
    for (const f of walk(path.resolve(process.cwd(), "src"))) {
      const code = fs.readFileSync(f, "utf8");
      const hits = code.match(/className="[^"]*\baq-select\b[^"]*\brounded-full\b[^"]*"/g) ?? [];
      if (hits.length) expect(path.basename(f)).toBe("TopRightControls.tsx");
      n += hits.length;
    }
    expect(n).toBe(2);
  });

  it("a forrásban sehol nem maradt `aq-btn-icon`, és minden ikongomb a p-0-t használja", () => {
    const files = walk(path.resolve(process.cwd(), "src"));
    const hits: string[] = [];
    let p0 = 0;
    for (const f of files) {
      const code = fs.readFileSync(f, "utf8");
      if (code.includes("aq-btn-icon")) hits.push(f);
      p0 += (code.match(/"[^"]*\baq-btn\b[^"]*\sp-0\b[^"]*"/g) ?? []).length;
    }
    expect(hits).toEqual([]);
    // 2026-12-18-án 22 szövegkonstans (az ActionMenu alapértékével és a PointList ⋯ gombjával) + a RadioPane sablonja
    expect(p0).toBeGreaterThanOrEqual(22);
  });
});
