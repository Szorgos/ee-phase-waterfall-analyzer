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

  it("a fejléc gép- és nyelvválasztója a terv szerinti lekerekített téglalap (K2): az alap `.aq-select` rajzolja, a magasság a változóból jön", () => {
    const base = findRule(".aq-select");
    expect(base).not.toBeNull();
    expect(base!.depth).toBe(0);
    // a sarok és a magasság az alapszabályból: 30 px a --aq-select-h változóból, a sarok a vezérlők közös sugara
    expect(base!.body).toMatch(/--aq-select-h:\s*30px/);
    expect(base!.body).toMatch(/(^|\s)height:\s*var\(--aq-select-h\)/);
    expect(base!.body).toMatch(/border-radius:\s*var\(--r-ctl\)/);

    // a fejlécben 32 px (az ikonos gombokkal egy magasság), a változón át: a szöveg így középen marad
    const shell = fs
      .readFileSync(path.resolve(process.cwd(), "src/shell/inspektor/shell.css"), "utf8")
      .replace(/\/\*[\s\S]*?\*\//g, "");
    const top = /(^|[}\s])\.e2-top-select\s*\{([^}]*)\}/.exec(shell);
    expect(top).not.toBeNull();
    expect(top![2]).toMatch(/--aq-select-h:\s*32px/);
    expect(top![2]).not.toMatch(/(^|[;\s])(height|line-height|border-radius)\s*:/);
    expect(/\.e2-topbar \.e2-top-icon\s*\{[^}]*height:\s*32px/.test(shell)).toBe(true);

    const tsx = fs.readFileSync(path.resolve(process.cwd(), "src/components/TopRightControls.tsx"), "utf8");
    const cls = (marker: string) => {
      const m = tsx.match(new RegExp(`className="([^"]*\\b${marker}\\b[^"]*)"`));
      expect(m, marker).not.toBeNull();
      return m![1].split(/\s+/);
    };
    for (const sel of ["e2-target-select", "e2-lang-select"]) {
      const c = cls(sel);
      expect(c).toEqual(expect.arrayContaining(["aq-select", "e2-top-select"]));
      // nincs rajta méretet vagy sarkot állító segédosztály (az rétegben van, és magától veszítene)
      expect(c.filter((x) => /^(h-|rounded|leading-)/.test(x)), sel).toEqual([]);
    }
    // a Motor-jelző saját szabályból pirula (nem segédosztályból)
    expect(cls("e2-engine-badge").filter((x) => /^(h-|rounded)/.test(x))).toEqual([]);
    const badge = /(^|[}\s])\.e2-engine-badge\s*\{([^}]*)\}/.exec(shell);
    expect(badge).not.toBeNull();
    expect(badge![2]).toMatch(/border-radius:\s*var\(--r-pill\)/);
    expect(badge![2]).toMatch(/(^|[;\s])height:\s*28px/);
  });

  it("minden .aq-select saját rajzolású (2026-12-20-tól az alapszabályban); pirulaváltozat már nincs", () => {
    const base = findRule(".aq-select")!;
    // az appearance:none, a fix magasság és a témaszínű nyíl az alapban van (részletek: kapszula-select.test.ts)
    expect(base.body).toMatch(/(^|[;\s])appearance:\s*none/);
    expect(base.body).toMatch(/-webkit-appearance:\s*none/);
    expect(base.body).toMatch(/background-image:\s*linear-gradient\([\s\S]*var\(--ink-muted\)/);
    expect(base.body).not.toMatch(/url\(/);
    // héberül a nyíl a másik oldalon
    expect(src).toMatch(/:root\[dir="rtl"\] \.aq-select\s*\{[^}]*background-position/);
    // K2: a fejléc választói a terv szerint lekerekített téglalapok; a pirulaváltozat szabálya és használata megszűnt
    expect(findRule(".aq-select.rounded-full")).toBeNull();
    let n = 0;
    for (const f of walk(path.resolve(process.cwd(), "src"))) {
      const code = fs.readFileSync(f, "utf8");
      n += (code.match(/className="[^"]*\baq-select\b[^"]*\brounded-full\b[^"]*"/g) ?? []).length;
    }
    expect(n).toBe(0);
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
    // 2026-12-18-án 22 szövegkonstans volt (az ActionMenu alapértékével és a PointList ⋯ gombjával) + a RadioPane
    // sablonja. 2026-12-24: a Zenetár Mappák, Listák, Sor és Rádió fülének sorműveletei a nézet saját stílusából
    // kapják a méretüket (zenetar.css, .aq-zt-muv), nem a p-0-ból; azóta 13 maradt.
    expect(p0).toBeGreaterThanOrEqual(13);
  });
});
