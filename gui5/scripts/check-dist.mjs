#!/usr/bin/env node
/**
 * Ellenőrzi, hogy a verziókövetett gui5/dist/ mappa pontosan 3 elvárt fájlt tartalmaz-e
 * (index.html, app.js, app.css), nem-ESM (IIFE) formátumú-e, és friss-e a forráshoz képest.
 * Használat: node scripts/check-dist.mjs
 */
import crypto from "node:crypto";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { execFileSync } from "node:child_process";
import { fileURLToPath } from "node:url";

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const gui5Dir = path.resolve(__dirname, "..");
const distDir = path.join(gui5Dir, "dist");
const expectedFiles = ["app.css", "app.js", "index.html"];

function sha256(filePath) {
  return crypto.createHash("sha256").update(fs.readFileSync(filePath)).digest("hex");
}

function listFiles(dir) {
  if (!fs.existsSync(dir)) return [];
  return fs.readdirSync(dir).sort();
}

const committed = listFiles(distDir);
if (JSON.stringify(committed) !== JSON.stringify(expectedFiles)) {
  console.error(`HIBA: gui5/dist tartalma nem egyezik a várt 3 fájllal: ${JSON.stringify(committed)} != ${JSON.stringify(expectedFiles)}`);
  process.exit(1);
}

// Ellenőrizzük, hogy a committed index.html nem-ESM (nincs type="module")
const committedHtml = fs.readFileSync(path.join(distDir, "index.html"), "utf8");
if (/type\s*=\s*["']module["']/i.test(committedHtml)) {
  console.error('HIBA: gui5/dist/index.html tartalmazza a type="module" attribútumot (file:// alatt WebKitGTK/WKWebView hibát adna).');
  process.exit(1);
}

// Ideiglenes mappába fordítunk, hogy a munkafát ne módosítsuk
const tmpOut = fs.mkdtempSync(path.join(os.tmpdir(), "aqulify-gui5-check-"));
try {
  execFileSync(
    process.execPath,
    [path.join(gui5Dir, "node_modules/vite/bin/vite.js"), "build", "--outDir", tmpOut],
    { cwd: gui5Dir, stdio: "inherit" }
  );

  const built = listFiles(tmpOut);
  if (JSON.stringify(built) !== JSON.stringify(expectedFiles)) {
    console.error(`HIBA: a friss build nem a várt 3 fájlt állította elő: ${JSON.stringify(built)}`);
    process.exit(1);
  }

  let mismatch = false;
  for (const name of expectedFiles) {
    const hCommitted = sha256(path.join(distDir, name));
    const hBuilt = sha256(path.join(tmpOut, name));
    if (hCommitted !== hBuilt) {
      console.error(`HIBA: gui5/dist/${name} elavult! Futtasd: cd gui5 && npm run build`);
      mismatch = true;
    }
  }
  if (mismatch) process.exit(1);

  console.log("gui5/dist rendben (3 fájl, nem-ESM IIFE, friss).");
} finally {
  fs.rmSync(tmpOut, { recursive: true, force: true });
}
