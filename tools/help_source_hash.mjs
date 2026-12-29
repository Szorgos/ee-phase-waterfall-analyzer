#!/usr/bin/env node
/**
 * Az angol súgócikkek SHA-256 ellenőrzőösszegének (első 12 hex jegy) kezelése a fordított cikkek fejlécében (`source:`).
 *
 * Használat:
 *   node tools/help_source_hash.mjs --write [--lang de,es]
 *   node tools/help_source_hash.mjs --check [--lang de,es]
 */
import crypto from "node:crypto";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const helpDir = path.join(root, "gui5", "help");
const enDir = path.join(helpDir, "en");

/** Az angol eredeti cikk első 12 jegyű SHA-256 összege (LF sorvégekkel). */
export function sourceHash(raw) {
  return crypto.createHash("sha256").update(raw.replace(/\r\n?/g, "\n"), "utf8").digest("hex").slice(0, 12);
}

function readEnHashes() {
  const map = new Map();
  for (const f of fs.readdirSync(enDir)) {
    if (!f.endsWith(".md")) continue;
    const raw = fs.readFileSync(path.join(enDir, f), "utf8");
    map.set(f.replace(/\.md$/, ""), sourceHash(raw));
  }
  return map;
}

function targetLangs(argLang) {
  if (argLang) return argLang.split(",").map((s) => s.trim()).filter(Boolean);
  return fs
    .readdirSync(helpDir, { withFileTypes: true })
    .filter((d) => d.isDirectory() && d.name !== "hu" && d.name !== "en")
    .map((d) => d.name)
    .sort();
}

function updateSourceHeader(raw, hash) {
  const norm = raw.replace(/\r\n?/g, "\n");
  const m = /^---\n([\s\S]*?)\n---\n([\s\S]*)$/.exec(norm);
  if (!m) throw new Error("hiányzó fejléc");
  const lines = m[1].split("\n");
  const idx = lines.findIndex((l) => l.startsWith("source:"));
  const line = `source: ${hash}`;
  if (idx >= 0) {
    if (lines[idx].trim() === line) return null;
    lines[idx] = line;
  } else {
    lines.push(line);
  }
  return `---\n${lines.join("\n")}\n---\n${m[2]}`;
}

function readSourceHeader(raw) {
  const m = /^---\n([\s\S]*?)\n---\n/.exec(raw.replace(/\r\n?/g, "\n"));
  if (!m) return null;
  const line = m[1].split("\n").find((l) => l.startsWith("source:"));
  return line ? line.slice("source:".length).trim() : null;
}

function main() {
  const args = process.argv.slice(2);
  const mode = args.includes("--write") ? "write" : args.includes("--check") ? "check" : null;
  const langIdx = args.indexOf("--lang");
  const langArg = langIdx >= 0 ? args[langIdx + 1] : null;
  if (!mode) {
    console.error("Használat: node tools/help_source_hash.mjs --write|--check [--lang de,es]");
    process.exit(2);
  }

  const enHashes = readEnHashes();
  const langs = targetLangs(langArg);
  let updated = 0;
  let stale = 0;
  let missing = 0;

  for (const lang of langs) {
    const dir = path.join(helpDir, lang);
    if (!fs.existsSync(dir)) continue;
    for (const f of fs.readdirSync(dir).sort()) {
      if (!f.endsWith(".md")) continue;
      const id = f.replace(/\.md$/, "");
      const enHash = enHashes.get(id);
      if (!enHash) {
        console.warn(`[ismeretlen] ${lang}/${id}: nincs angol eredeti`);
        continue;
      }
      const fp = path.join(dir, f);
      const raw = fs.readFileSync(fp, "utf8");
      if (mode === "write") {
        const next = updateSourceHeader(raw, enHash);
        if (next !== null) {
          fs.writeFileSync(fp, next, "utf8");
          updated++;
        }
      } else {
        const cur = readSourceHeader(raw);
        if (!cur) {
          console.warn(`[hiányzik] ${lang}/${id}: nincs source mező (várt: ${enHash})`);
          missing++;
        } else if (cur !== enHash) {
          console.warn(`[elavult] ${lang}/${id}: source=${cur}, aktuális angol=${enHash}`);
          stale++;
        }
      }
    }
  }

  if (mode === "write") {
    console.log(`Frissítve: ${updated} fájl (${langs.join(", ") || "nincs fordított nyelv"}).`);
  } else {
    console.log(`Ellenőrizve (${langs.join(", ") || "nincs fordított nyelv"}): ${missing} hiányzó, ${stale} elavult.`);
  }
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  main();
}
