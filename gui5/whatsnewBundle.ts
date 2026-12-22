// Fordításkor a ../whatsnew.json legutóbbi verziói a felületbe kerülnek (az egyszeri újdonságablakhoz, hálózat nélkül).
import fs from "node:fs";
import path from "node:path";

/** Ennyi legutóbbi verzió kerül a csomagba (az ablak legfeljebb hármat mutat). */
const KEEP = 6;

type Entry = { version: string; notes?: Record<string, unknown> };

export function bundledWhatsNew(): Entry[] {
  const raw = fs.readFileSync(path.resolve(__dirname, "../whatsnew.json"), "utf8");
  const versions = (JSON.parse(raw) as { versions: Entry[] }).versions;
  const num = (v: string) => v.split(".").reduce((n, part) => n * 10000 + Number(part), 0);
  return [...versions]
    .sort((a, b) => num(b.version) - num(a.version))
    .slice(0, KEEP)
    .map(({ version, notes }) => {
      // Az angollal egyező (le nem fordított) nyelveket elhagyjuk: a felület amúgy is angolra esik vissza
      const en = JSON.stringify(notes?.en);
      const kept = Object.entries(notes ?? {}).filter(([code, list]) => code === "en" || JSON.stringify(list) !== en);
      return { version, notes: Object.fromEntries(kept) };
    });
}
