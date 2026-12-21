// Őrteszt a legördülő választók (select) elcsúszott szövege ellen (2026-12-20, kapszula-select).
//
// A hiba: az `.aq-select` a natív legördülő kirajzolására hagyatkozott. Egyes motorokban (a tulajdonos képernyőképein:
// ▼ nyíl, a szöveg a doboz tetején, kb. 36 px-es doboz) a motor a szöveget és a nyilat a saját témájából helyezi el, nem
// a CSS-ünk szerint. A javítás: minden `.aq-select` saját rajzolású (`appearance: none`), a doboz magassága egyetlen
// változóból (`--aq-select-h`) jön, a `line-height` ennyi mínusz a keret, a nyíl pedig a doboz közepére rajzolt „V”.
//
// A jsdom nem rajzol, ezért ez a teszt a forrás CSS-t és a komponenseket ellenőrzi (mint az ikongomb.test.ts). A valódi
// kirajzolást az élő próba nézte meg (jelentés: jelentes-kapszula-select-2026-12-20.md).
// Mit fog meg: ha valaki kiveszi az `appearance: none`-t, a `line-height`-ot a magasságból, vagy egy szabály közvetlenül
// a `height`-ot állítja az `.aq-select`-en (a változó helyett), vagy egy új `<select>` kimarad az `.aq-select`-ből.
import fs from "node:fs";
import path from "node:path";
import { describe, expect, it } from "vitest";

const ROOT = process.cwd();
const SRC = path.resolve(ROOT, "src");

const walk = (dir: string, re: RegExp): string[] =>
  fs.readdirSync(dir, { withFileTypes: true }).flatMap((e) => {
    const p = path.join(dir, e.name);
    return e.isDirectory() ? walk(p, re) : re.test(e.name) && !/\.test\.tsx?$/.test(e.name) ? [p] : [];
  });

interface Rule {
  file: string;
  selector: string;
  body: string;
  depth: number; // 0: rétegen/média-blokkon kívül
}

/** A CSS szabályai (a legbelső `szelektor { törzs }` párok); a mélység a körülvevő @-blokkok száma. */
function parseRules(file: string): Rule[] {
  const css = fs.readFileSync(file, "utf8").replace(/\/\*[\s\S]*?\*\//g, "");
  const out: Rule[] = [];
  let depth = 0;
  let selStart = 0;
  for (let i = 0; i < css.length; i++) {
    const ch = css[i];
    if (ch === "{") {
      const end = css.indexOf("}", i);
      const body = css.slice(i + 1, end);
      const sel = css.slice(selStart, i).trim();
      if (!body.includes("{") && !sel.startsWith("@")) {
        out.push({ file: path.relative(ROOT, file).split(path.sep).join("/"), selector: sel, body, depth });
        i = end; // a törzset átugorjuk
        selStart = i + 1;
        continue;
      }
      depth++;
      selStart = i + 1;
    } else if (ch === "}") {
      depth--;
      selStart = i + 1;
    } else if (ch === ";" && depth >= 0) {
      selStart = i + 1;
    }
  }
  return out;
}

const decl = (body: string, prop: string): string | null => {
  const m = body.match(new RegExp(`(?:^|[;\\s])${prop.replace(/[-]/g, "\\-")}\\s*:\\s*([^;]+)`));
  return m ? m[1].trim() : null;
};

const cssFiles = [...walk(path.join(SRC, "styles"), /\.css$/), ...walk(path.join(SRC, "shell"), /\.css$/)];
const rules = cssFiles.flatMap(parseRules);
const selRules = rules.filter((r) => /\.aq-select\b/.test(r.selector));
const base = rules.find((r) => r.selector === ".aq-select" && r.depth === 0)!;

describe("őrteszt: az .aq-select saját rajzolású, középre rajzolt szöveggel és nyíllal", () => {
  it("az alap .aq-select rétegen kívül van, és motorfüggetlenül rajzolt (appearance: none, fix magasság, line-height)", () => {
    expect(base, "nincs `.aq-select` szabály a rétegen kívül").toBeDefined();
    expect(base.body).toMatch(/(^|[;\s])appearance:\s*none/);
    expect(base.body).toMatch(/-webkit-appearance:\s*none/);
    expect(decl(base.body, "box-sizing")).toBe("border-box");
    expect(decl(base.body, "height")).toBe("var(--aq-select-h)");
    expect(decl(base.body, "--aq-select-h")).toBe("30px");
    // a szövegsor kitölti a tartalmat: így középen áll akkor is, ha a motor a sort a doboz tetejéhez simítaná
    expect(decl(base.body, "line-height")).toBe("calc(var(--aq-select-h) - 2 * var(--stroke))");
    expect(decl(base.body, "padding-block")).toBe("0");
    // a nyíl a téma színéből, külső fájl nélkül, a doboz függőleges közepén
    expect(base.body).toMatch(/background-image:\s*linear-gradient\([\s\S]*var\(--ink-muted\)/);
    expect(base.body).not.toMatch(/url\(/);
    expect(decl(base.body, "background-position")).toMatch(/\) 50%,[^;]*\) 50%$/);
    // a doboz sarka marad a DESIGN.md vezérlősarka, a keret a vezérlőhatár
    expect(decl(base.body, "border-radius")).toBe("var(--r-ctl)");
    expect(decl(base.body, "border")).toMatch(/var\(--border-strong\)/);
  });

  it("a magasságot minden más szabály a --aq-select-h változón át állítja, nem közvetlenül a height-on", () => {
    const bad: string[] = [];
    for (const r of selRules) {
      if (r === base) continue;
      const h = decl(r.body, "height");
      if (h !== null && !/^var\(--aq-select-h\)$/.test(h)) bad.push(`${r.file}: ${r.selector} { height: ${h} } – használd a --aq-select-h változót`);
      if (decl(r.body, "line-height") !== null) bad.push(`${r.file}: ${r.selector} { line-height } – a base számolja a magasságból`);
    }
    expect(bad, "az `.aq-select` magassága és line-height-ja összetartozik").toEqual([]);
    // a kis EQ-választó és az alsó részletpanel ténylegesen a változón át kisebb
    const small = selRules.find((r) => r.selector === ".aq-select.aq-eq-ctl-sm");
    expect(small, "hiányzik az `.aq-select.aq-eq-ctl-sm` szabály").toBeDefined();
    expect(decl(small!.body, "--aq-select-h")).toBe("25px");
    const bottom = selRules.find((r) => /data-dock="bottom"/.test(r.selector));
    expect(bottom, "hiányzik az alsó dokk .aq-select szabálya").toBeDefined();
    expect(decl(bottom!.body, "--aq-select-h")).toBe("26px");
  });

  it("a kisebb belső margó mellett is marad hely a nyílnak (a szöveg nem csúszik a nyílra)", () => {
    const px = (v: string | null, idx: number) => Number((v ?? "").split(/\s+/)[idx]?.replace("px", ""));
    const arrowRoom = (r: Rule, def: { pad: number; arrow: number }) => {
      const padEnd = px(decl(r.body, "padding-inline"), 1) || def.pad;
      const arrow = Number((decl(r.body, "--aq-select-arrow") ?? `${def.arrow}px`).replace("px", ""));
      return padEnd - (arrow + 5); // a nyíl bal széle előtti szabad sáv: ≥ 4 px, hogy a szöveg ne érjen hozzá
    };
    const padBase = px(decl(base.body, "padding-inline"), 1);
    const arrowBase = Number(decl(base.body, "--aq-select-arrow")!.replace("px", ""));
    expect(padBase - (arrowBase + 5)).toBeGreaterThanOrEqual(4);
    for (const r of selRules) {
      if (r === base || decl(r.body, "padding-inline") === null) continue;
      expect(arrowRoom(r, { pad: padBase, arrow: arrowBase }), `${r.selector}`).toBeGreaterThanOrEqual(4);
    }
  });

  it("héberül a nyíl a másik oldalon", () => {
    const rtl = rules.find((r) => r.selector === ':root[dir="rtl"] .aq-select');
    expect(rtl, "hiányzik a jobbról balra író szabály").toBeDefined();
    expect(decl(rtl!.body, "background-position")).toMatch(/^var\(--aq-select-arrow\) 50%/);
  });

  it("minden <select> az .aq-select osztályt használja (nincs natív, motorfüggő legördülő)", () => {
    const missing: string[] = [];
    let total = 0;
    for (const f of walk(SRC, /\.tsx$/)) {
      const code = fs.readFileSync(f, "utf8");
      const re = /<select\b/g;
      let m: RegExpExecArray | null;
      while ((m = re.exec(code))) {
        // a nyitó címke vége: az első, nem zárójelek közötti `>`
        let depth = 0;
        let i = m.index + m[0].length;
        for (; i < code.length; i++) {
          const c = code[i];
          if (c === "{") depth++;
          else if (c === "}") depth--;
          else if (c === ">" && depth === 0) break;
        }
        const tag = code.slice(m.index, i);
        total++;
        if (!/\baq-select\b/.test(tag)) missing.push(`${path.relative(ROOT, f)}: ${tag.slice(0, 60).replace(/\s+/g, " ")}`);
      }
    }
    expect(total).toBeGreaterThan(60);
    expect(missing).toEqual([]);
  });
});
