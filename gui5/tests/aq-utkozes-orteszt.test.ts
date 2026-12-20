// Őrteszt a „néma segédosztályok” ellen (2026-12-20).
//
// A hiba: a `.aq-*` komponensosztályok rétegen kívül vannak (app.css), a Tailwind segédosztályai az `@layer utilities`
// rétegben. A rétegen kívüli szabály mindig győz, ezért ha ugyanazon az elemen a `.aq-btn` és egy `px-2` / `text-[11px]` /
// `rounded-md` áll, a segédosztály hatástalan: a kód mást ír, mint amit a képernyő mutat.
//
// A teszt a forrásban megkeresi az ilyen párokat: egy `.aq-*` osztály, amelynek (rétegen kívüli, nyers) szabálya állít
// egy tulajdonságot, és ugyanabban a `className`-ben (vagy ugyanabban a szövegkonstansban) egy olyan segédosztály, amely
// ugyanazt a tulajdonságot állítaná. A 2026-12-20-án meglévő eseteket a `fixtures/aq-utkozes-kivetelek.json` rögzíti
// (kiindulás, nem helyeslés: a gyökérjavítás, az `@layer components`, külön döntés). Az új ütközés, vagy egy ismert pár
// sűrűbb előfordulása bukik. Kivétellistát újraírni csak tudatos döntéssel szabad: `AQ_UTKOZES_KIIR=1 npx vitest run
// tests/aq-utkozes-orteszt.test.ts` (az indoklás mező megmarad).
//
// Határai: csak a változatlan (variáns nélküli) segédosztályokat nézi; a `hover:`, `sm:` stb. előtagúakat nem. A
// feltételes ágakat ugyanazon elemnek veszi (ez inkább túlzó, mint kihagyó). Ha a CSS-ben van célzott `.aq-x.segédosztály`
// szabály (például `.aq-btn.p-0`), az a pár szándékosan győz, és nem ütközés.
import fs from "node:fs";
import path from "node:path";
import { describe, expect, it } from "vitest";

const ROOT = process.cwd();
const SRC = path.resolve(ROOT, "src");
const FIXTURE = path.resolve(ROOT, "tests/fixtures/aq-utkozes-kivetelek.json");

type Fam = string;

const walk = (dir: string, re: RegExp): string[] =>
  fs.readdirSync(dir, { withFileTypes: true }).flatMap((e) => {
    const p = path.join(dir, e.name);
    return e.isDirectory() ? walk(p, re) : re.test(e.name) && !/\.test\.tsx?$/.test(e.name) ? [p] : [];
  });

/** CSS-tulajdonság → a vele ütköző „család” (több család is lehet, a rövidítések miatt). */
function cssFamilies(prop: string): Fam[] {
  if (prop === "padding") return ["pad-x", "pad-y"];
  if (/^padding-(inline|left|right)/.test(prop)) return ["pad-x"];
  if (/^padding-(block|top|bottom)/.test(prop)) return ["pad-y"];
  if (prop === "margin") return ["mar-x", "mar-y"];
  if (/^margin-(inline|left|right)/.test(prop)) return ["mar-x"];
  if (/^margin-(block|top|bottom)/.test(prop)) return ["mar-y"];
  if (prop === "border-radius") return ["radius"];
  if (/^border(-(top|right|bottom|left|inline|block))?(-(width|color|style))?$/.test(prop)) return ["border"];
  if (prop === "background" || prop === "background-color" || prop === "background-image") return ["bg"];
  if (prop === "color") return ["color"];
  if (prop === "font-size") return ["font-size"];
  if (prop === "font-weight") return ["font-weight"];
  if (prop === "font-family") return ["font-family"];
  if (prop === "line-height") return ["line-height"];
  if (prop === "text-align") return ["text-align"];
  if (prop === "justify-content") return ["justify"];
  if (prop === "align-items") return ["items"];
  if (prop === "gap" || prop === "column-gap" || prop === "row-gap") return ["gap"];
  if (prop === "width") return ["width"];
  if (prop === "height") return ["height"];
  if (prop === "min-height") return ["min-height"];
  if (prop === "min-width") return ["min-width"];
  if (prop === "display") return ["display"];
  if (prop === "white-space") return ["white-space"];
  if (prop === "opacity") return ["opacity"];
  return [];
}

const SIZE_WORDS = "(?:xs|sm|base|lg|xl|[2-9]xl)";

/** Segédosztály → a család, amit állít (null: nem vizsgált). */
function utilFamilies(u: string): Fam[] {
  u = u.replace(/^!/, "").replace(/!$/, "");
  if (/^-?px-/.test(u) || /^p[lr]-/.test(u)) return ["pad-x"];
  if (/^py-/.test(u) || /^p[tb]-/.test(u)) return ["pad-y"];
  if (/^p-/.test(u)) return ["pad-x", "pad-y"];
  if (/^-?m[xlr]-/.test(u)) return ["mar-x"];
  if (/^-?m[ytb]-/.test(u)) return ["mar-y"];
  if (/^-?m-/.test(u)) return ["mar-x", "mar-y"];
  if (/^rounded(-|$)/.test(u)) return ["radius"];
  if (/^border(-(t|r|b|l|x|y|s|e))?(-|$)/.test(u) && !/^border-(solid|dashed|dotted|none|collapse)/.test(u)) return ["border"];
  if (/^bg-(?!clip|origin|size|position|repeat|no-repeat|gradient|linear|radial|conic|blend|fixed|local|scroll)/.test(u)) return ["bg"];
  if (new RegExp(`^text-(?:${SIZE_WORDS}|\\[\\d+(?:\\.\\d+)?(?:px|rem|em)\\])$`).test(u)) return ["font-size"];
  if (/^text-(left|center|right|start|end|justify)$/.test(u)) return ["text-align"];
  if (/^text-(wrap|nowrap|balance|pretty|ellipsis|clip)$/.test(u)) return [];
  if (/^text-/.test(u)) return ["color"];
  if (/^font-(thin|extralight|light|normal|medium|semibold|bold|extrabold|black)$/.test(u)) return ["font-weight"];
  if (/^font-(mono|sans|serif)$/.test(u)) return ["font-family"];
  if (/^leading-/.test(u)) return ["line-height"];
  if (/^justify-(?!items|self)/.test(u)) return ["justify"];
  if (/^items-/.test(u)) return ["items"];
  if (/^gap-/.test(u)) return ["gap"];
  if (/^w-/.test(u)) return ["width"];
  if (/^h-/.test(u)) return ["height"];
  if (/^min-h-/.test(u)) return ["min-height"];
  if (/^min-w-/.test(u)) return ["min-width"];
  if (/^(block|inline-block|inline|flex|inline-flex|grid|inline-grid|hidden|contents)$/.test(u)) return ["display"];
  if (/^whitespace-/.test(u)) return ["white-space"];
  if (/^opacity-/.test(u)) return ["opacity"];
  return [];
}

/** A `h-*` px-értéke (h-[26px], h-6 = 24 px), a min-height elleni összevetéshez. */
function utilHeightPx(u: string): number | null {
  const m = u.match(/^h-\[(\d+(?:\.\d+)?)px\]$/) ?? null;
  if (m) return Number(m[1]);
  const n = u.match(/^h-(\d+(?:\.\d+)?)$/);
  return n ? Number(n[1]) * 4 : null;
}

interface CssInfo {
  fams: Map<string, Set<Fam>>; // .aq-osztály → családok
  minHeight: Map<string, number>; // .aq-osztály → min-height px
  targeted: Set<string>; // "aq-btn|p-0": célzott `.aq-btn.p-0` szabály van
}

function parseCss(files: string[]): CssInfo {
  const info: CssInfo = { fams: new Map(), minHeight: new Map(), targeted: new Set() };
  for (const f of files) {
    const css = fs.readFileSync(f, "utf8").replace(/\/\*[\s\S]*?\*\//g, "");
    let depth = 0;
    let selStart = 0;
    for (let i = 0; i < css.length; i++) {
      const ch = css[i];
      if (ch === "{") {
        if (depth === 0) {
          const sel = css.slice(selStart, i).trim();
          const end = css.indexOf("}", i);
          const body = css.slice(i + 1, end);
          if (!sel.startsWith("@") && !body.includes("{")) {
            for (const part of sel.split(",").map((s) => s.trim())) {
              const simple = part.match(/^\.(aq-[\w-]+)$/);
              const comp = part.match(/^\.(aq-[\w-]+)\.([\w-]+|\\?\[[^\]]*\])$/);
              if (comp) info.targeted.add(`${comp[1]}|${comp[2]}`);
              if (!simple) continue;
              const name = simple[1];
              const set = info.fams.get(name) ?? new Set<Fam>();
              for (const decl of body.split(";")) {
                const c = decl.indexOf(":");
                if (c < 0) continue;
                const prop = decl.slice(0, c).trim();
                for (const fam of cssFamilies(prop)) set.add(fam);
                if (prop === "min-height") {
                  const px = decl.slice(c + 1).match(/(\d+(?:\.\d+)?)px/);
                  if (px) info.minHeight.set(name, Number(px[1]));
                }
              }
              info.fams.set(name, set);
            }
          }
        }
        depth++;
      } else if (ch === "}") {
        depth--;
        if (depth === 0) selStart = i + 1;
      } else if (ch === ";" && depth === 0) {
        selStart = i + 1;
      }
    }
  }
  return info;
}

export interface Conflict {
  aq: string;
  util: string;
}

/** Egy elem osztálylistájának ütközései (a CSS ismeretében). */
export function conflictsOf(tokens: string[], css: CssInfo): Conflict[] {
  const aqs = tokens.filter((t) => css.fams.has(t));
  const out: Conflict[] = [];
  for (const util of tokens) {
    if (util.includes(":") || util.startsWith("aq-")) continue;
    const fams = utilFamilies(util);
    const hPx = utilHeightPx(util);
    for (const aq of aqs) {
      if (css.targeted.has(`${aq}|${util}`)) continue;
      const own = css.fams.get(aq)!;
      let hit = fams.some((f) => own.has(f));
      // `h-*` a `min-height` alatt hatástalan: csak akkor, ha kisebb a minimumnál
      if (!hit && hPx !== null && css.minHeight.has(aq) && hPx < css.minHeight.get(aq)!) hit = true;
      if (hit && !out.some((o) => o.aq === aq && o.util === util)) out.push({ aq, util });
    }
  }
  return out;
}

/** A `className=` kifejezések és az azokon kívüli, `aq-` osztályt tartalmazó szövegkonstansok osztálylistái. */
export function classGroups(code: string): string[][] {
  const groups: string[][] = [];
  const literal = /"((?:[^"\\\n]|\\.)*)"|'((?:[^'\\\n]|\\.)*)'|`((?:[^`\\]|\\.)*)`/g;
  const covered: Array<[number, number]> = [];
  // A sablonszöveg `${...}` részeinek szövegkonstansait is bejárja (egy szint mélyen: `${x ? "px-3" : ""}`).
  const tokensOf = (text: string): string[] => {
    const toks = text
      .replace(/\$\{[^}]*\}/g, " ")
      .split(/\s+/)
      .filter(Boolean);
    for (const inner of text.matchAll(/\$\{([^}]*)\}/g)) {
      for (const n of inner[1].matchAll(/"([^"\\\n]*)"|'([^'\\\n]*)'/g)) toks.push(...(n[1] ?? n[2] ?? "").split(/\s+/).filter(Boolean));
    }
    return toks;
  };

  const attr = /className\s*=\s*/g;
  let m: RegExpExecArray | null;
  while ((m = attr.exec(code))) {
    const start = m.index + m[0].length;
    let end = start;
    if (code[start] === '"') end = code.indexOf('"', start + 1) + 1;
    else if (code[start] === "{") {
      let d = 0;
      for (end = start; end < code.length; end++) {
        if (code[end] === "{") d++;
        else if (code[end] === "}" && --d === 0) {
          end++;
          break;
        }
      }
    } else continue;
    covered.push([m.index, end]);
    const expr = code.slice(start, end);
    const toks: string[] = [];
    let l: RegExpExecArray | null;
    literal.lastIndex = 0;
    while ((l = literal.exec(expr))) toks.push(...tokensOf(l[1] ?? l[2] ?? l[3] ?? ""));
    if (toks.length) groups.push(toks);
  }
  literal.lastIndex = 0;
  let l: RegExpExecArray | null;
  while ((l = literal.exec(code))) {
    if (covered.some(([a, b]) => l!.index >= a && l!.index < b)) continue;
    const text = l[1] ?? l[2] ?? l[3] ?? "";
    if (!/(^|\s)aq-[\w-]+/.test(text) || text.length > 300) continue;
    groups.push(tokensOf(text));
  }
  return groups;
}

const cssInfo = parseCss(walk(path.join(SRC, "styles"), /\.css$/));

function scanAll(): Map<string, number> {
  const counts = new Map<string, number>();
  for (const f of walk(SRC, /\.tsx?$/)) {
    const rel = path.relative(SRC, f).split(path.sep).join("/");
    const code = fs.readFileSync(f, "utf8");
    for (const g of classGroups(code)) {
      for (const c of conflictsOf(g, cssInfo)) {
        const key = `${rel}|${c.aq}|${c.util}`;
        counts.set(key, (counts.get(key) ?? 0) + 1);
      }
    }
  }
  return counts;
}

interface Fixture {
  indoklas: string;
  ismert: Record<string, number>;
}

describe("őrteszt: .aq-* komponensosztály + ugyanazt állító segédosztály (néma segédosztály)", () => {
  it("a szkenner felismeri a tulajdonságot állító és a célzottan felülírt párt", () => {
    const css = parseCss(walk(path.join(SRC, "styles"), /\.css$/));
    const tokens = (s: string) => s.split(/\s+/);
    expect(conflictsOf(tokens("aq-btn text-[11px]"), css)).toEqual([{ aq: "aq-btn", util: "text-[11px]" }]);
    expect(conflictsOf(tokens("aq-btn px-2 py-1"), css).map((c) => c.util)).toEqual(["px-2", "py-1"]);
    expect(conflictsOf(tokens("aq-select h-[28px] w-full"), css).map((c) => c.util)).toEqual(["h-[28px]"]);
    // a magasság a min-height alatt hatástalan
    expect(conflictsOf(tokens("aq-btn h-6"), css).map((c) => c.util)).toEqual(["h-6"]);
    // célzott szabály van: nem ütközés; nem állított tulajdonság: nem ütközés; variáns: nem vizsgált
    expect(conflictsOf(tokens("aq-btn p-0 justify-start"), css)).toEqual([]);
    expect(conflictsOf(tokens("aq-btn shrink-0 w-6 hover:px-2"), css)).toEqual([]);
    // a className kifejezés minden ágát egy elemnek veszi
    const g = classGroups('<b className={`aq-btn ${x ? "px-3" : ""}`} />');
    expect(g).toHaveLength(1);
    expect(conflictsOf(g[0], css).map((c) => c.util)).toEqual(["px-3"]);
  });

  it("a forrásban nincs új ütközés (a 2026-12-20-i ismert esetek a kivétellistán vannak)", () => {
    const found = scanAll();
    if (process.env.AQ_UTKOZES_KIIR === "1") {
      let indoklas =
        "A 2026-12-20-i felmérés kiindulása: ezek a párok már a bevezetéskor ütköztek, a segédosztály hatástalan (az .aq-* rétegen kívül van). Nem helyeslés: a gyökérjavítás (@layer components, külön döntés) után a lista törölhető. Új párt ide felvenni tilos, a segédosztályt kell elhagyni, vagy célzott .aq-x.segédosztály szabályt írni az app.css-be (mint .aq-btn.p-0).";
      try {
        indoklas = (JSON.parse(fs.readFileSync(FIXTURE, "utf8")) as Fixture).indoklas;
      } catch {
        // első kiírás
      }
      const ismert = Object.fromEntries([...found.entries()].sort(([a], [b]) => (a < b ? -1 : 1)));
      fs.writeFileSync(FIXTURE, JSON.stringify({ indoklas, ismert }, null, 1) + "\n");
    }
    const fx = JSON.parse(fs.readFileSync(FIXTURE, "utf8")) as Fixture;
    expect(fx.indoklas.length).toBeGreaterThan(40);
    const ujak: string[] = [];
    for (const [key, n] of found) {
      const allowed = fx.ismert[key] ?? 0;
      if (n > allowed) ujak.push(`${key} (${n} db, engedélyezett: ${allowed})`);
    }
    expect(
      ujak,
      "Új néma segédosztály: a .aq-* rétegen kívüli szabálya győz. Hagyd el a segédosztályt, vagy írj célzott .aq-x.segédosztály szabályt az app.css-be.",
    ).toEqual([]);
  });

  it("a kivétellista fájljai léteznek (a törölt fájl bejegyzése ne maradjon)", () => {
    const fx = JSON.parse(fs.readFileSync(FIXTURE, "utf8")) as Fixture;
    const missing = [...new Set(Object.keys(fx.ismert).map((k) => k.split("|")[0]))].filter(
      (rel) => !fs.existsSync(path.join(SRC, rel)),
    );
    expect(missing).toEqual([]);
  });
});
