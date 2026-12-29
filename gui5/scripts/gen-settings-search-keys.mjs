// A Beállítások keresőjének szókészletét állítja elő a lapok forrásából:
//   node scripts/gen-settings-search-keys.mjs           -> megírja a src/views/settings/settingsSearchKeys.ts fájlt
//   node scripts/gen-settings-search-keys.mjs --check   -> csak összevet; eltérésnél 1-gyel lép ki
// Szabály (a settings-a-terv teszt ugyanezt számolja újra): a lap fájljaiban t("kulcs") alakban használt kulcs,
// amelynek magyar szövege legfeljebb 48 karakter, nincs benne változó, és nem mondatvégi jellel zárul;
// a sorrend az első előfordulásé.
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const gui5 = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const target = path.join(gui5, "src/views/settings/settingsSearchKeys.ts");
const hu = JSON.parse(fs.readFileSync(path.join(gui5, "../i18n/gui/hu.json"), "utf8"));

const FILES = {
  device: ["DeviceTab"],
  output: ["OutputTab", "StreamerList"],
  player: ["PlayerTab"],
  rate: ["RateTab", "LoadAdvisorCard"],
  general: ["GeneralTab"],
  keys: ["KeysTab"],
};

let out =
  "// GENERÁLT a lapok forrásából (a Beállítások keresőjének szókészlete): scripts/gen-settings-search-keys.mjs.\n" +
  "// Kézzel ne szerkeszd; a settings-a-terv teszt ugyanezzel a szabállyal újraszámolja, és eltérésnél bukik.\n" +
  "export const SETTINGS_SEARCH_KEYS = {\n";
for (const [tab, names] of Object.entries(FILES)) {
  const keys = [];
  for (const name of names) {
    const src = fs.readFileSync(path.join(gui5, `src/views/settings/${name}.tsx`), "utf8");
    for (const m of src.matchAll(/\bt\("([A-Za-z0-9_.]+)"\)/g)) if (!keys.includes(m[1])) keys.push(m[1]);
  }
  const kept = keys.filter((k) => {
    const v = hu[k];
    return typeof v === "string" && v.length <= 48 && !/[{}]/.test(v) && !/[.!?:]$/.test(v);
  });
  out += `  ${tab}: [\n${kept.map((k) => `    "${k}",\n`).join("")}  ],\n`;
}
out += "} as const;\n";

if (process.argv.includes("--check")) {
  const now = fs.existsSync(target) ? fs.readFileSync(target, "utf8").replace(/\r\n/g, "\n") : "";
  if (now !== out) {
    console.error("settingsSearchKeys.ts elavult: futtasd a scripts/gen-settings-search-keys.mjs szkriptet");
    process.exit(1);
  }
  console.log("settingsSearchKeys.ts naprakész");
} else {
  fs.writeFileSync(target, out);
  console.log(`megírva: ${path.relative(gui5, target)}`);
}
