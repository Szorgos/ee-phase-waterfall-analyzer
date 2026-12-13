#!/usr/bin/env node
/**
 * Paritás-pillanatkép (V3 újradizájn, terv 5. pont; DESIGN.md 13. pont).
 *
 * Statikusan kigyűjti a gui5/src forrásából (tesztfájlok nélkül):
 * - a `data-testid` értékeket: a literálokat szó szerint, a sablonokat (pl. `cover-quick-mod-${id}`) előtagként
 *   (`cover-quick-mod-*`); a `testId` / `testIdPrefix` propoknak átadott literálokat is;
 * - az i18n-kulcsokat: minden olyan karakterlánc-literált, ami kulcs az `i18n/gui/hu.json`-ban.
 *
 * Használat:
 *   node scripts/testid-snapshot.mjs                 # kiírja a mostani állapotot (JSON)
 *   node scripts/testid-snapshot.mjs --write <commit> # felülírja a tests/parity/*-5.1.2.json pillanatképet
 *
 * A pillanatkép egyszer készül az 5.1.2-ből (ae1e1b7); a parity.test.ts ugyanezzel a kigyűjtővel hasonlít.
 */
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const gui5Dir = path.resolve(__dirname, "..");

function walk(dir, out = []) {
  for (const ent of fs.readdirSync(dir, { withFileTypes: true })) {
    const p = path.join(dir, ent.name);
    if (ent.isDirectory()) walk(p, out);
    else if (/\.(tsx?|jsx?)$/.test(ent.name) && !/\.test\./.test(ent.name)) out.push(p);
  }
  return out;
}

/** A `{` utáni kiegyensúlyozott kifejezés (a karakterlánc-literálok belsejét átugorva). */
function readBalanced(src, start) {
  let depth = 0;
  let i = start;
  while (i < src.length) {
    const c = src[i];
    if (c === '"' || c === "'") {
      const q = c;
      i++;
      while (i < src.length && src[i] !== q) i += src[i] === "\\" ? 2 : 1;
    } else if (c === "`") {
      i++;
      while (i < src.length && src[i] !== "`") {
        if (src[i] === "\\") i += 2;
        else if (src[i] === "$" && src[i + 1] === "{") {
          const end = readBalanced(src, i + 1);
          i = end;
        } else i++;
      }
    } else if (c === "{") depth++;
    else if (c === "}") {
      depth--;
      if (depth === 0) return i;
    }
    i++;
  }
  return src.length - 1;
}

/** A kifejezés karakterlánc-literáljai: "x" / 'x' szó szerint, `x${y}` előtagként („x*”). */
function literalsIn(expr) {
  const out = [];
  const re = /"((?:[^"\\]|\\.)*)"|'((?:[^'\\]|\\.)*)'|`((?:[^`\\]|\\.)*)`/g;
  for (const m of expr.matchAll(re)) {
    if (m[1] !== undefined) out.push(m[1]);
    else if (m[2] !== undefined) out.push(m[2]);
    else {
      const body = m[3];
      const idx = body.indexOf("${");
      if (idx < 0) out.push(body);
      else if (idx > 0) out.push(`${body.slice(0, idx)}*`);
    }
  }
  return out.filter((s) => s.length > 0);
}

export function collectTestIds(files) {
  const ids = new Set();
  for (const f of files) {
    const src = fs.readFileSync(f, "utf8");
    const re = /\b(data-testid|testId|testIdPrefix)\s*([=:])\s*/g;
    let m;
    while ((m = re.exec(src))) {
      const at = m.index + m[0].length;
      const c = src[at];
      if (c === '"' || c === "'" || c === "`") {
        const end = src.indexOf(c, at + 1);
        if (end > at) for (const s of literalsIn(src.slice(at, end + 1))) ids.add(s);
      } else if (c === "{") {
        const end = readBalanced(src, at);
        for (const s of literalsIn(src.slice(at + 1, end))) ids.add(s);
      }
    }
  }
  return [...ids].filter((s) => /^[\w*-]+$/.test(s) && s !== "*").sort();
}

/**
 * A forrás teljes karakterlánc-literáljai egy egyszerű lexerrel: a megjegyzéseket átugorja, a "…" és '…' literál nem
 * nyúlhat át soron (JS-ben sem), a `…${…}…` sablont a beágyazott kifejezéssel együtt lépi át. (Az első, reguláris
 * kifejezéses változat egy `${A}-${B}` típussablon után a fájl hátralévő részét egyetlen sablonnak nézte.)
 * Kifejezést tartalmazó sablon nem ad teljes literált, ahogy az első változatban sem.
 */
function stringLiterals(src) {
  const out = [];
  const n = src.length;
  let i = 0;
  while (i < n) {
    const c = src[i];
    if (c === "/" && src[i + 1] === "/") {
      const e = src.indexOf("\n", i);
      i = e < 0 ? n : e;
    } else if (c === "/" && src[i + 1] === "*") {
      const e = src.indexOf("*/", i + 2);
      i = e < 0 ? n : e + 2;
    } else if (c === '"' || c === "'") {
      let j = i + 1;
      let s = "";
      while (j < n && src[j] !== c && src[j] !== "\n") {
        if (src[j] === "\\") {
          s += src[j + 1] ?? "";
          j += 2;
        } else s += src[j++];
      }
      if (src[j] === c) out.push(s);
      i = j + 1;
    } else if (c === "`") {
      let j = i + 1;
      let s = "";
      let expr = false;
      while (j < n && src[j] !== "`") {
        if (src[j] === "\\") {
          s += src[j + 1] ?? "";
          j += 2;
        } else if (src[j] === "$" && src[j + 1] === "{") {
          // a beágyazott kifejezés literáljai is számítanak (pl. `${t("mod.on")}`)
          expr = true;
          const end = readBalanced(src, j + 1);
          out.push(...stringLiterals(src.slice(j + 2, end)));
          j = end + 1;
        } else s += src[j++];
      }
      if (!expr) out.push(s);
      i = j + 1;
    } else i++;
  }
  return out;
}

export function collectI18nKeys(files, huKeys) {
  const keys = new Set();
  for (const f of files) {
    for (const s of stringLiterals(fs.readFileSync(f, "utf8"))) {
      if (s && huKeys.has(s)) keys.add(s);
    }
  }
  return [...keys].sort();
}

export function currentSnapshot() {
  const files = walk(path.join(gui5Dir, "src"));
  const hu = JSON.parse(fs.readFileSync(path.resolve(gui5Dir, "../i18n/gui/hu.json"), "utf8"));
  return {
    testids: collectTestIds(files),
    i18nKeys: collectI18nKeys(files, new Set(Object.keys(hu))),
  };
}

const isMain = process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url);
if (isMain) {
  const snap = currentSnapshot();
  const wi = process.argv.indexOf("--write");
  if (wi > 0) {
    const commit = process.argv[wi + 1];
    if (!commit) {
      console.error("HIBA: --write <commit> kell (a forrás commitja).");
      process.exit(1);
    }
    const dir = path.join(gui5Dir, "tests/parity");
    fs.mkdirSync(dir, { recursive: true });
    const head = { forras: `${commit} (5.1.2)`, kigyujto: "gui5/scripts/testid-snapshot.mjs" };
    fs.writeFileSync(path.join(dir, "testids-5.1.2.json"), `${JSON.stringify({ ...head, testids: snap.testids }, null, 2)}\n`);
    fs.writeFileSync(path.join(dir, "i18n-5.1.2.json"), `${JSON.stringify({ ...head, kulcsok: snap.i18nKeys }, null, 2)}\n`);
    console.log(`Pillanatkép kiírva: ${snap.testids.length} testid, ${snap.i18nKeys.length} i18n-kulcs.`);
  } else {
    console.log(JSON.stringify(snap, null, 2));
  }
}
