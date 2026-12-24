#!/usr/bin/env node
/**
 * Paritás-alap írása (asztali újradizájn, G0; paritas-szabaly 3/1): a mostani forrásból pillanatkép a
 * `tests/parity/alap/` mappába. Az 5.1.2-es alap (`tests/parity/*-5.1.2.json`) megmarad, a kettő együtt érvényes.
 *
 * Használat (a gui5 mappából):
 *   node scripts/paritas/alap.mjs --write "<forrás megnevezése, pl. v5.3.0 (commit)>" [--vezerlok <vezerlok.txt>]
 *   node scripts/paritas/alap.mjs                # csak kiírja a mostani számokat
 *
 * A `--vezerlok` a futó felületről kigyűjtött lista (`kigyujto.mjs` kimenete); ezt Chrome-mal és elszigetelt motorral
 * az `elo.sh alap` állítja elő, és ugyanezt a parancsot hívja a végén. Az áthelyezési lista (`athelyezesek.json`)
 * kézzel szerkesztett fájl: új alap írásakor megmarad, és a tesztnek kell jeleznie, ha egy bejegyzése elavult.
 */
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { currentSnapshot } from "../testid-snapshot.mjs";
import { uzenetLista } from "./uzenetek.mjs";

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const gui5Dir = path.resolve(__dirname, "../..");
const alapDir = path.join(gui5Dir, "tests/parity/alap");

const snap = currentSnapshot();
const uzenetek = uzenetLista(gui5Dir);
const wi = process.argv.indexOf("--write");
if (wi < 0) {
  console.log(`testid: ${snap.testids.length}, i18n-kulcs: ${snap.i18nKeys.length}, üzenettípus: ${uzenetek.length}`);
} else {
  const forras = process.argv[wi + 1];
  if (!forras || forras.startsWith("--")) {
    console.error('HIBA: --write "<forrás megnevezése>" kell (verzió és commit).');
    process.exit(1);
  }
  fs.mkdirSync(alapDir, { recursive: true });
  const json = (nev, obj) => fs.writeFileSync(path.join(alapDir, nev), `${JSON.stringify(obj, null, 2)}\n`);
  json("forras.json", { forras, kigyujto: "gui5/scripts/paritas/alap.mjs" });
  json("testids.json", { forras, testids: snap.testids });
  json("i18n.json", { forras, kulcsok: snap.i18nKeys });
  fs.writeFileSync(path.join(alapDir, "uzenetek.txt"), `# forrás: ${forras}\n# típus\tmezők\thívóhely\n${uzenetek.join("\n")}\n`);
  const moves = path.join(alapDir, "athelyezesek.json");
  if (!fs.existsSync(moves)) {
    json("athelyezesek.json", {
      leiras:
        "Szándékos áthelyezések és megszüntetések az asztali újradizájnban (A irány), az új alaphoz képest. Egy vezérlő, testid, i18n-kulcs vagy motorüzenet csak akkor tűnhet el a helyéről, ha itt szerepel, okkal és a tulajdonosi döntés dátumával. A vezérlőknél a „regi” és az „uj” az összevető azonossága (pl. „button #btn-x”), az „uj”: null megszüntetést jelent.",
      vezerlok: [],
      testids: [],
      i18n: [],
      uzenetek: [],
    });
  }
  const vi = process.argv.indexOf("--vezerlok");
  if (vi > 0) {
    const f = process.argv[vi + 1];
    const szoveg = fs.readFileSync(f, "utf8").replace(/\r\n/g, "\n");
    fs.writeFileSync(path.join(alapDir, "vezerlok.txt"), szoveg);
  }
  console.log(
    `Alap kiírva (${forras}): ${snap.testids.length} testid, ${snap.i18nKeys.length} i18n-kulcs, ${uzenetek.length} üzenettípus` +
      (vi > 0 ? ", vezérlőlista átvéve." : "; a vezérlőlista nem változott."),
  );
}
