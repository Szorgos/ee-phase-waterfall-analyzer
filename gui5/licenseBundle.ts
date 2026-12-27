/**
 * A felületbe csomagolt npm-csomagok licencei (`third_party/gui5-npm-LICENSES.txt`).
 *
 * A listát nem a `package.json` adja, hanem maga a fordítás: minden olyan `node_modules`-beli csomag, amelynek a kódja a
 * `dist/app.js`-be kerül, plusz a `tailwindcss` (ennek a stílusai az `app.css`-be kerülnek, de modulként nem látszik).
 * Fordításkor a bővítmény összeveti a fájllal, és ha eltér, a fordítás leáll. A fájlt ez írja újra:
 *
 *   node scripts/npm-licenses.mjs
 *
 * A szövegek a csomagok saját licencfájljaiból jönnek; licencfájl nélküli csomagnál a fordítás hibát ad.
 */
import fs from "node:fs";
import path from "node:path";
import type { Plugin } from "vite";

const OUTPUT = path.resolve(__dirname, "../third_party/gui5-npm-LICENSES.txt");
/** Csak a stílusfájlban jelennek meg, a modulgráfban nem. */
const CSS_ONLY = ["tailwindcss"];
/** A GPL-3.0-val összeférő licencek, amelyeket elfogadunk; mást egyenként kell megvizsgálni. */
const ALLOWED = ["MIT", "ISC", "BSD-2-Clause", "BSD-3-Clause", "Apache-2.0", "0BSD"];

interface Pkg {
  name: string;
  version: string;
  license: string;
  copyright: string[];
  text: string;
}

/** A modul útvonalához tartozó csomag mappája (`…/node_modules/<név>` vagy `…/node_modules/@hatókör/<név>`). */
function packageDir(id: string): string | null {
  const norm = id.replace(/\\/g, "/").replace(/^\0/, "").split("?")[0]!;
  const at = norm.lastIndexOf("/node_modules/");
  if (at < 0) return null;
  const rest = norm.slice(at + "/node_modules/".length).split("/");
  const parts = rest[0]!.startsWith("@") ? rest.slice(0, 2) : rest.slice(0, 1);
  return `${norm.slice(0, at)}/node_modules/${parts.join("/")}`;
}

function readPackage(dir: string): Pkg {
  const meta = JSON.parse(fs.readFileSync(path.join(dir, "package.json"), "utf8")) as { name: string; version: string; license?: string };
  const files = fs.readdirSync(dir).filter((f) => /^(licen[cs]e|copying|notice)(\.|-|$)/i.test(f)).sort();
  if (files.length === 0) throw new Error(`${meta.name}: nincs licencfájl a csomagban`);
  const text = files
    .map((f) => fs.readFileSync(path.join(dir, f), "utf8").replace(/\r\n?/g, "\n").trim())
    .join("\n\n");
  const license = meta.license ?? "";
  if (!ALLOWED.includes(license)) throw new Error(`${meta.name}: ismeretlen licenc („${license}”), a GPL-3.0-val való összeférést ellenőrizni kell`);
  const copyright = [...new Set(text.split("\n").map((l) => l.trim()).filter((l) => /^(portions )?copyright\s+(\(c\)|©|\d)/i.test(l)))];
  return { name: meta.name, version: meta.version, license, copyright, text };
}

function render(pkgs: Pkg[]): string {
  const rule = "=".repeat(100);
  const head = [
    "Az Aqulify felületébe (gui5/dist) csomagolt npm-csomagok és licenceik.",
    "Generált fájl: node gui5/scripts/npm-licenses.mjs. Kézzel ne szerkeszd.",
    "",
    ...pkgs.map((p) => `  ${p.name} ${p.version} – ${p.license}`),
  ];
  const body = pkgs.map((p) =>
    [rule, `${p.name} ${p.version}`, `Licenc: ${p.license}`, ...p.copyright, rule, "", p.text].join("\n")
  );
  return `${[head.join("\n"), ...body].join("\n\n")}\n`;
}

export function npmLicensesPlugin(): Plugin {
  return {
    name: "aqulify-npm-licenses",
    generateBundle(_options, bundle) {
      const dirs = new Set<string>();
      for (const chunk of Object.values(bundle)) {
        if (chunk.type !== "chunk") continue;
        for (const [id, info] of Object.entries(chunk.modules)) {
          const dir = info.renderedLength > 0 ? packageDir(id) : null;
          if (dir) dirs.add(dir);
        }
      }
      for (const name of CSS_ONLY) dirs.add(path.resolve(__dirname, "node_modules", name).replace(/\\/g, "/"));
      const unique = new Map([...dirs].map(readPackage).map((p) => [`${p.name}@${p.version}`, p]));
      const text = render([...unique.values()].sort((a, b) => a.name.localeCompare(b.name, "en") || a.version.localeCompare(b.version, "en")));
      if (process.env.AQ_WRITE_LICENSES === "1") {
        fs.writeFileSync(OUTPUT, text);
        return;
      }
      const current = fs.existsSync(OUTPUT) ? fs.readFileSync(OUTPUT, "utf8").replace(/\r\n?/g, "\n") : "";
      if (current !== text) this.error("third_party/gui5-npm-LICENSES.txt elavult. Futtasd: cd gui5 && node scripts/npm-licenses.mjs");
    },
  };
}
