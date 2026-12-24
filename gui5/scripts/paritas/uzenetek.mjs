#!/usr/bin/env node
/**
 * A felület által küldhető motorüzenetek listája (asztali újradizájn, G0; paritas-szabaly 3/3).
 *
 * Forrás: a `ClientMessage` unió a `src/ws/protocol.ts`-ben (típus és mezők), valamint a hívóhelyek: egy típusnak
 * akkor van hívóhelye, ha a neve karakterlánc-literálként szerepel a `src/` valamelyik nem tesztfájljában a
 * `protocol.ts`-en kívül (sablonnál az előtag, pl. `set_module_`). A lista statikus: azt mutatja, mit TUD küldeni a
 * felület, nem azt, hogy egy futásban mi ment ki (azt a `kigyujto.mjs` külön fájlba írja).
 *
 * Kimenet soronként: típus ⇥ mezők (vesszővel, a választható mező után `?`) ⇥ van | nincs
 * Használat: node scripts/paritas/uzenetek.mjs        # kiírja a mostani listát
 */
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const gui5Dir = path.resolve(__dirname, "../..");

function walk(dir, out = []) {
  for (const ent of fs.readdirSync(dir, { withFileTypes: true })) {
    const p = path.join(dir, ent.name);
    if (ent.isDirectory()) walk(p, out);
    else if (/\.(tsx?|jsx?)$/.test(ent.name) && !/\.test\./.test(ent.name)) out.push(p);
  }
  return out;
}

/** Megjegyzések eltávolítása (a karakterlánc-literálokat érintetlenül hagyja). */
function megjegyzesNelkul(src) {
  let out = "";
  let i = 0;
  const n = src.length;
  while (i < n) {
    const c = src[i];
    if (c === "/" && src[i + 1] === "/") {
      const e = src.indexOf("\n", i);
      i = e < 0 ? n : e;
    } else if (c === "/" && src[i + 1] === "*") {
      const e = src.indexOf("*/", i + 2);
      i = e < 0 ? n : e + 2;
    } else if (c === '"' || c === "'" || c === "`") {
      let j = i + 1;
      while (j < n && src[j] !== c) j += src[j] === "\\" ? 2 : 1;
      out += src.slice(i, j + 1);
      i = j + 1;
    } else {
      out += c;
      i++;
    }
  }
  return out;
}

/** Felső szintű darabolás egy elválasztó mentén (zárójelek és literálok mélységét követve). */
function darabol(s, elv) {
  const out = [];
  let depth = 0;
  let cur = "";
  for (let i = 0; i < s.length; i++) {
    const c = s[i];
    if (c === '"' || c === "'" || c === "`") {
      let j = i + 1;
      while (j < s.length && s[j] !== c) j += s[j] === "\\" ? 2 : 1;
      cur += s.slice(i, j + 1);
      i = j;
      continue;
    }
    if (c === "{" || c === "(" || c === "[" || c === "<") depth++;
    else if (c === "}" || c === ")" || c === "]" || (c === ">" && s[i - 1] !== "=")) depth--;
    if (c === elv && depth === 0) {
      out.push(cur);
      cur = "";
    } else cur += c;
  }
  if (cur.trim()) out.push(cur);
  return out.map((x) => x.trim()).filter(Boolean);
}

/** A `ClientMessage` unió tagjai: [{ tipusok: [...], mezok: [...] }]. Ismeretlen alakú tagnál hibát dob. */
export function clientMessageTagok(protoSrc) {
  const src = megjegyzesNelkul(protoSrc);
  const start = src.indexOf("export type ClientMessage =");
  if (start < 0) throw new Error("A protocol.ts-ben nincs `export type ClientMessage =`.");
  let depth = 0;
  let end = -1;
  for (let i = start; i < src.length; i++) {
    const c = src[i];
    if (c === '"' || c === "'" || c === "`") {
      let j = i + 1;
      while (j < src.length && src[j] !== c) j += src[j] === "\\" ? 2 : 1;
      i = j;
      continue;
    }
    if (c === "{" || c === "(" || c === "[") depth++;
    else if (c === "}" || c === ")" || c === "]") depth--;
    else if (c === ";" && depth === 0) {
      end = i;
      break;
    }
  }
  if (end < 0) throw new Error("A ClientMessage unió vége nem található.");
  const body = src.slice(src.indexOf("=", start) + 1, end);
  const tagok = [];
  for (const tag of darabol(body, "|")) {
    if (!tag.startsWith("{") || !tag.endsWith("}")) {
      throw new Error(`A ClientMessage egy tagja nem objektum-literál (a kigyűjtőt bővíteni kell): ${tag.slice(0, 60)}`);
    }
    const mezok = [];
    let tipusok = [];
    for (const f of darabol(tag.slice(1, -1), ";")) {
      const m = /^([A-Za-z_$][\w$]*)(\??)\s*:\s*([\s\S]+)$/.exec(f);
      if (!m) throw new Error(`Nem értelmezhető mező a ClientMessage-ben: ${f.slice(0, 60)}`);
      if (m[1] === "type") {
        tipusok = darabol(m[3], "|").map((t) => {
          const lit = /^"([^"]+)"$/.exec(t) ?? /^'([^']+)'$/.exec(t);
          if (lit) return lit[1];
          const tpl = /^`([^`$]*)\$\{/.exec(t);
          if (tpl) return `${tpl[1]}*`;
          throw new Error(`Nem literál üzenettípus a ClientMessage-ben: ${t.slice(0, 60)}`);
        });
      } else mezok.push(`${m[1]}${m[2]}`);
    }
    if (!tipusok.length) throw new Error(`Típus nélküli tag a ClientMessage-ben: ${tag.slice(0, 60)}`);
    tagok.push({ tipusok, mezok });
  }
  return tagok;
}

/** A küldhető üzenetek rendezett szöveges listája (soronként: típus ⇥ mezők ⇥ van|nincs). */
export function uzenetLista(dir = gui5Dir) {
  const protoFile = path.join(dir, "src/ws/protocol.ts");
  const tagok = clientMessageTagok(fs.readFileSync(protoFile, "utf8"));
  const forras = walk(path.join(dir, "src"))
    .filter((f) => path.resolve(f) !== path.resolve(protoFile))
    .map((f) => megjegyzesNelkul(fs.readFileSync(f, "utf8")))
    .join("\n");
  const perTipus = new Map();
  for (const t of tagok) {
    for (const tipus of t.tipusok) {
      if (!perTipus.has(tipus)) perTipus.set(tipus, new Map());
      const m = perTipus.get(tipus);
      for (const f of t.mezok) {
        const nev = f.replace(/\?$/, "");
        // ha ugyanaz a típus több alakban szerepel, a mező csak akkor kötelező, ha mindenhol az
        m.set(nev, m.has(nev) ? m.get(nev) || f.endsWith("?") : f.endsWith("?"));
      }
    }
  }
  const sorok = [];
  for (const [tipus, m] of perTipus) {
    const van = tipus.endsWith("*")
      ? forras.includes(`\`${tipus.slice(0, -1)}\${`)
      : forras.includes(`"${tipus}"`) || forras.includes(`'${tipus}'`);
    const mezok = [...m.entries()].map(([nev, opc]) => `${nev}${opc ? "?" : ""}`).sort();
    sorok.push(`${tipus}\t${mezok.join(",")}\t${van ? "van" : "nincs"}`);
  }
  return sorok.sort();
}

const isMain = process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url);
if (isMain) console.log(uzenetLista().join("\n"));
