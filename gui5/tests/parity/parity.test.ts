import fs from "node:fs";
import path from "node:path";
import { describe, expect, it } from "vitest";
// A pillanatképet ugyanez a kigyűjtő írta az 5.1.2-ből (ae1e1b7), így a két oldal azonos szabállyal készül.
import { currentSnapshot } from "../../scripts/testid-snapshot.mjs";

/**
 * Paritásteszt (terv-v3-megvalositas.md 5. pont; DESIGN.md 13. pont): az 5.1.2 minden testid-je és i18n-kulcsa
 * megvan, vagy szándékos áthelyezésként szerepel az `athelyezesek.json`-ban. Az élő tesztek szelektorai is védve vannak.
 */

interface Athelyezes {
  regi: string;
  uj: string | null;
  ok: string;
  dontes: string;
}

const dir = path.resolve(process.cwd(), "tests/parity");
const readJson = <T>(name: string): T => JSON.parse(fs.readFileSync(path.join(dir, name), "utf8")) as T;

const base = readJson<{ forras: string; testids: string[] }>("testids-5.1.2.json");
const baseI18n = readJson<{ forras: string; kulcsok: string[] }>("i18n-5.1.2.json");
const moves = readJson<{ testids: Athelyezes[]; i18n: Athelyezes[] }>("athelyezesek.json");
const now = currentSnapshot() as { testids: string[]; i18nKeys: string[] };

/** Egy testid vagy előtag (`x*`) jelen van-e a mostani forrásban: szó szerint, vagy egy sablon-előtag lefedi. */
function present(id: string, ids: readonly string[]): boolean {
  if (ids.includes(id)) return true;
  const isPrefix = id.endsWith("*");
  const plain = isPrefix ? id.slice(0, -1) : id;
  return ids.some((x) => {
    const xPrefix = x.endsWith("*");
    const xPlain = xPrefix ? x.slice(0, -1) : x;
    // sablon a forrásban (`x-${id}`) lefedi a szó szerinti azonosítót; előtag-szelektort (`^=`) a szó szerinti is kielégít
    if (xPrefix && plain.startsWith(xPlain)) return true;
    return isPrefix && xPlain.startsWith(plain);
  });
}

describe("V3 paritás: testid-ek és i18n-kulcsok az 5.1.2-hez képest", () => {
  it("a pillanatkép az 5.1.2-es forrásból készült, és nem üres", () => {
    expect(base.forras).toContain("ae1e1b7");
    expect(base.testids.length).toBeGreaterThan(600);
    expect(baseI18n.kulcsok.length).toBeGreaterThan(900);
  });

  it("minden 5.1.2-es testid megvan, vagy szándékos áthelyezés", () => {
    const moved = new Map(moves.testids.map((m) => [m.regi, m]));
    const missing = base.testids.filter((id) => !present(id, now.testids) && !moved.has(id));
    expect(missing).toEqual([]);
  });

  it("az áthelyezési lista minden bejegyzése indokolt, és az új helye létezik, ha a régi már eltűnt", () => {
    for (const m of moves.testids) {
      expect(m.ok.length, m.regi).toBeGreaterThan(10);
      expect(m.dontes, m.regi).toMatch(/\d{4}-\d{2}-\d{2}/);
      expect(base.testids.includes(m.regi) || present(m.regi, base.testids), m.regi).toBe(true);
      if (!present(m.regi, now.testids) && m.uj) {
        expect(present(m.uj, now.testids), `${m.regi} → ${m.uj}`).toBe(true);
      }
    }
  });

  it("minden 5.1.2-es i18n-kulcs használatban van, vagy szándékos áthelyezés", () => {
    const moved = new Set(moves.i18n.map((m) => m.regi));
    const missing = baseI18n.kulcsok.filter((k) => !now.i18nKeys.includes(k) && !moved.has(k));
    expect(missing).toEqual([]);
  });

  it("a felület minden i18n-kulcsa megvan magyarul és angolul is", () => {
    const hu = JSON.parse(fs.readFileSync(path.resolve(process.cwd(), "../i18n/gui/hu.json"), "utf8"));
    const en = JSON.parse(fs.readFileSync(path.resolve(process.cwd(), "../i18n/gui/en.json"), "utf8"));
    const noEn = now.i18nKeys.filter((k) => typeof hu[k] !== "string" || typeof en[k] !== "string");
    expect(noEn).toEqual([]);
  });

  it("az élő tesztek (tests/live/gui5_*.js) minden testid-szelektora megvan a mostani forrásban", () => {
    const liveDir = path.resolve(process.cwd(), "../tests/live");
    const files = fs.readdirSync(liveDir).filter((f) => /^gui5_.*\.js$/.test(f));
    expect(files.length).toBeGreaterThan(0);
    const sel = new Set<string>();
    for (const f of files) {
      const src = fs.readFileSync(path.join(liveDir, f), "utf8");
      for (const m of src.matchAll(/data-testid([=~^*]*)["']?([A-Za-z0-9_-]+)/g)) {
        const prefix = m[1]?.includes("^") ? "*" : "";
        sel.add(`${m[2]}${prefix}`);
      }
    }
    // a terv szerint 39 szelektor (+ egy előtag): ha ennél kevesebbet talál, a kigyűjtés romlott el
    expect(sel.size).toBeGreaterThanOrEqual(39);
    const missing = [...sel].filter((s) => !present(s, now.testids));
    expect(missing).toEqual([]);
  });
});
