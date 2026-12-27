#!/usr/bin/env node
/**
 * A third_party/gui5-npm-LICENSES.txt újraírása a tényleges fordítás alapján (lásd licenseBundle.ts). Nem ír a dist-be.
 * Használat: node scripts/npm-licenses.mjs
 */
import path from "node:path";
import { fileURLToPath } from "node:url";
import { build } from "vite";

process.env.AQ_WRITE_LICENSES = "1";
await build({ root: path.resolve(path.dirname(fileURLToPath(import.meta.url)), ".."), logLevel: "warn", build: { write: false } });
console.log("third_party/gui5-npm-LICENSES.txt frissítve.");
