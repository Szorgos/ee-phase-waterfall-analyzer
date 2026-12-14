import { beforeEach, describe, expect, it, vi } from "vitest";

const sentMessages: Array<Record<string, unknown>> = [];
vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: Record<string, unknown>) => {
    sentMessages.push(msg);
    return true;
  },
  sendEngineBinary: () => true,
  subscribeSpectrum: () => () => {},
  subscribeEqResponse: () => () => {},
  getLastSpectrum: () => null,
  getLastEqResponse: () => null,
}));

import { applyImportedConfig } from "./importApply";
import {
  buildOpraIndex,
  downloadOpraDb,
  downloadOpraLogo,
  filterOpraVendors,
  OPRA_LOGO_MAX_BYTES,
  OPRA_LOGO_URL,
  pngSize,
  readOpraLogoCache,
  writeOpraLogoCache,
  opraEqToImport,
  opraFold,
  opraPresetName,
  OpraLoadError,
  OPRA_DB_URL,
  parseOpraJsonl,
  readOpraCache,
  searchOpraProducts,
  writeOpraCache,
  type OpraEq,
} from "./opraDb";
import { MOTOR_MAX_EQ_BANDS } from "./presets";

/*
 * Rögzített minta: 9 változatlan sor az OPRA `dist/database_v1.jsonl` fájljából (letöltve 2026-12-13).
 * Forrás: https://github.com/opra-project/OPRA – az adatok licence CC BY-SA 4.0
 * (https://creativecommons.org/licenses/by-sa/4.0/). Szerzők: AutoEQ, oratory1990.
 * A teljes fájl (12,6 MB) nem kerül a tárolóba.
 */
const SAMPLE = [
  `{"type":"vendor","id":"kiiboom","data":{"name":"KiiBOOM"}}`,
  `{"type":"eq","id":"kiiboom:evoke::autoeq_hi_end_portable","data":{"author":"AutoEQ","details":"Measured by Hi End Portable","type":"parametric_eq","parameters":{"gain_db":-4,"bands":[{"type":"low_shelf","frequency":105,"gain_db":-1.4,"q":0.7},{"type":"peak_dip","frequency":170,"gain_db":-1.9,"q":1.47},{"type":"peak_dip","frequency":7619,"gain_db":3.3,"q":4.48},{"type":"peak_dip","frequency":5275,"gain_db":3.1,"q":3.96},{"type":"peak_dip","frequency":1400,"gain_db":-1.3,"q":2.18},{"type":"high_shelf","frequency":10000,"gain_db":2.2,"q":0.7},{"type":"peak_dip","frequency":666,"gain_db":0.4,"q":1.44},{"type":"peak_dip","frequency":67,"gain_db":0.6,"q":1.76},{"type":"peak_dip","frequency":27,"gain_db":-0.5,"q":2.55},{"type":"peak_dip","frequency":116,"gain_db":-0.4,"q":2.83}]},"product_id":"kiiboom::evoke"}}`,
  `{"type":"product","id":"kiiboom::evoke","data":{"name":"Evoke","type":"headphones","subtype":"in_ear","vendor_id":"kiiboom","line_art_svg":"assets/35/bb/35bb6ea54a565f6d7f672c9b9a68db361863d5cef43ebbd70d9a4d333d192103.svg","line_art_96x64_png":"assets/35/bb/35bb6ea54a565f6d7f672c9b9a68db361863d5cef43ebbd70d9a4d333d192103.v1.96x64.png"}}`,
  `{"type":"vendor","id":"sennheiser","data":{"name":"Sennheiser","logo":"assets/8c/c5/8cc5dcc3248e4e9578656cca184e7cbbbad84a97a83132bfc22ed59e8f4d86b6.png","blurb":"Sennheiser electronic GmbH & Co. KG is a German audio equipment manufacturer headquartered in Wedemark. Sennheiser specializes in equipment for both the consumer and professional audio markets, including microphones, headphones, and loudspeakers."}}`,
  `{"type":"eq","id":"sennheiser:momentum_true_wireless::oratory1990_harman_target","data":{"author":"oratory1990","details":"Harman Target","link":"https://www.dropbox.com/s/f1y0z06kn9h6vl4/Sennheiser%20Momentum%20True%20Wireless.pdf?dl=0","type":"parametric_eq","parameters":{"gain_db":-10.3,"bands":[{"type":"peak_dip","frequency":180,"gain_db":-6.3,"q":0.45},{"type":"peak_dip","frequency":800,"gain_db":0.7,"q":2},{"type":"peak_dip","frequency":1800,"gain_db":-4,"q":1.1},{"type":"high_shelf","frequency":2200,"gain_db":10,"q":0.7},{"type":"peak_dip","frequency":3300,"gain_db":4,"q":1.1},{"type":"peak_dip","frequency":7000,"gain_db":-7.8,"q":3.3},{"type":"low_pass","frequency":8000,"slope":12},{"type":"peak_dip","frequency":8300,"gain_db":2,"q":4},{"type":"peak_dip","frequency":10000,"gain_db":-9,"q":4},{"type":"peak_dip","frequency":10000,"gain_db":-5,"q":1}]},"product_id":"sennheiser::momentum_true_wireless"}}`,
  `{"type":"product","id":"sennheiser::momentum_true_wireless","data":{"name":"Momentum True Wireless","type":"headphones","subtype":"in_ear","vendor_id":"sennheiser","line_art_svg":"assets/35/bb/35bb6ea54a565f6d7f672c9b9a68db361863d5cef43ebbd70d9a4d333d192103.svg","line_art_96x64_png":"assets/35/bb/35bb6ea54a565f6d7f672c9b9a68db361863d5cef43ebbd70d9a4d333d192103.v1.96x64.png"}}`,
  `{"type":"vendor","id":"dan_clark_audio","data":{"name":"Dan Clark Audio","logo":"assets/d2/c1/d2c1a2df9c8282f1cfa2bed4a718d5c8ccd639a1a8a49618814ae6c461549bf3.png","blurb":"Dan Clark Audio LLC is an American audio equipment manufacturer headquartered in San Diego, California. Dan Clark Audio specializes in equipment for the high-end consumer audio market, including planar magnetic headphones."}}`,
  `{"type":"eq","id":"dan_clark_audio:aeon_flow_closed::oratory1990_harman_target_astelkern_kann_20_band_eq_setting","data":{"author":"oratory1990","details":"Harman Target • AstelKern KANN 20 band EQ setting","link":"https://www.dropbox.com/s/sfn4dtwjdh8xc9h/MrSpeakers%20Aeon%20Flow%20Closed%20%28AstelKern%20KANN%2020%20band%20setting%29.pdf?dl=0","type":"parametric_eq","parameters":{"gain_db":-0.4,"bands":[{"type":"peak_dip","frequency":30,"gain_db":-1.1,"q":2.5},{"type":"peak_dip","frequency":1000,"gain_db":-3.9,"q":2.5},{"type":"peak_dip","frequency":45,"gain_db":-0.2,"q":2.5},{"type":"peak_dip","frequency":1500,"gain_db":-1.7,"q":2.5},{"type":"peak_dip","frequency":60,"gain_db":0.6,"q":2.5},{"type":"peak_dip","frequency":2000,"gain_db":0.3,"q":2.5},{"type":"peak_dip","frequency":90,"gain_db":-0.4,"q":2.5},{"type":"peak_dip","frequency":3000,"gain_db":0,"q":2.5},{"type":"peak_dip","frequency":120,"gain_db":0.4,"q":2.5},{"type":"peak_dip","frequency":4000,"gain_db":-1,"q":2.5},{"type":"peak_dip","frequency":180,"gain_db":0.2,"q":2.5},{"type":"peak_dip","frequency":6000,"gain_db":-5,"q":2.5},{"type":"peak_dip","frequency":250,"gain_db":-1,"q":2.5},{"type":"peak_dip","frequency":8000,"gain_db":0.7,"q":2.5},{"type":"peak_dip","frequency":380,"gain_db":-1.4,"q":2.5},{"type":"peak_dip","frequency":12000,"gain_db":-2,"q":2.5},{"type":"peak_dip","frequency":500,"gain_db":-2.1,"q":2.5},{"type":"peak_dip","frequency":14000,"gain_db":0,"q":2.5},{"type":"peak_dip","frequency":750,"gain_db":-2.6,"q":2.5},{"type":"peak_dip","frequency":18000,"gain_db":-2,"q":2.5}]},"product_id":"dan_clark_audio::aeon_flow_closed"}}`,
  `{"type":"product","id":"dan_clark_audio::aeon_flow_closed","data":{"name":"Aeon Flow Closed","type":"headphones","subtype":"over_the_ear","vendor_id":"dan_clark_audio","line_art_svg":"assets/43/ba/43ba50c7d8a22ae336e189858cfaf8c8810bdc4f0c39c87a094a412be3c4f867.svg","line_art_96x64_png":"assets/43/ba/43ba50c7d8a22ae336e189858cfaf8c8810bdc4f0c39c87a094a412be3c4f867.v1.96x64.png"}}`,
].join("\n");

const KIIBOOM_EQ = "kiiboom:evoke::autoeq_hi_end_portable";
const SENN_EQ = "sennheiser:momentum_true_wireless::oratory1990_harman_target";
const DCA_EQ = "dan_clark_audio:aeon_flow_closed::oratory1990_harman_target_astelkern_kann_20_band_eq_setting";

function eqById(id: string): OpraEq {
  const e = parseOpraJsonl(SAMPLE).eqs.find((x) => x.id === id);
  if (!e) throw new Error(`nincs: ${id}`);
  return e;
}

describe("OPRA JSONL feldolgozó (valódi sorok)", () => {
  it("a mintából gyártó → termék → beállítás lánc lesz, hiba nélkül", () => {
    const db = parseOpraJsonl(SAMPLE);
    expect(db.badLines).toBe(0);
    expect(db.orphans).toBe(0);
    expect(db.vendors.map((v) => v.name)).toEqual(["Dan Clark Audio", "KiiBOOM", "Sennheiser"]);
    expect(db.products).toHaveLength(3);
    expect(db.eqs).toHaveLength(3);
    const senn = db.eqs.find((e) => e.id === SENN_EQ)!;
    expect(senn.author).toBe("oratory1990");
    expect(senn.details).toBe("Harman Target");
    expect(senn.link).toMatch(/^https:\/\/www\.dropbox\.com\//);
    expect(senn.gainDb).toBe(-10.3);
    expect(senn.bands[6]).toEqual({ type: "low_pass", frequency: 8000, slope: 12 });
    const evoke = db.products.find((p) => p.id === "kiiboom::evoke")!;
    expect(evoke).toEqual({ id: "kiiboom::evoke", vendorId: "kiiboom", name: "Evoke", subtype: "in_ear" });
  });

  it("hiányos utolsó sor, árva beállítás és ismeretlen elemtípus: számolva, a többi megmarad", () => {
    const lines = SAMPLE.split("\n");
    const truncated = lines[1]!.slice(0, 200); // megszakadt letöltés
    const orphan = lines[1]!.replace(/"product_id":"kiiboom::evoke"/, '"product_id":"nincs::ilyen"');
    const text = [...lines, orphan, `{"type":"review","id":"x","data":{}}`, truncated].join("\n");
    const db = parseOpraJsonl(text);
    expect(db.badLines).toBe(1);
    expect(db.orphans).toBe(1);
    expect(db.eqs).toHaveLength(3);
  });

  it("hibás sávú beállítás nem kerül be (csonka EQ-t nem kínálunk)", () => {
    const lines = SAMPLE.split("\n");
    lines[1] = lines[1]!.replace(`{"type":"peak_dip","frequency":170,`, `{"type":"peak_dip","frequency":"x",`);
    const db = parseOpraJsonl(lines.join("\n"));
    expect(db.badLines).toBe(1);
    expect(db.eqs.find((e) => e.id === KIIBOOM_EQ)).toBeUndefined();
  });

  it("használható beállítás nélkül hibát ad (nem üres „sikeres” adatbázist)", () => {
    expect(() => parseOpraJsonl("<html>Not Found</html>")).toThrow(OpraLoadError);
    expect(() => parseOpraJsonl(SAMPLE.split("\n").filter((l) => !l.includes('"type":"eq"')).join("\n"))).toThrow(
      OpraLoadError
    );
  });
});

describe("OPRA → motorsáv átalakítás", () => {
  it("polc és csúcs: típus, APO-mód, a fájl értékei; a gain_db a profil preampje", () => {
    const r = opraEqToImport(eqById(KIIBOOM_EQ));
    expect(r.preamp).toBe(-4);
    expect(r.skipped).toEqual([]);
    expect(r.bandsL).toHaveLength(10);
    expect(r.eqSplit).toBe(false);
    expect(r.bandsL[0]).toEqual({ type: 5, mode: 6, slope: 0, freq: 105, gain: -1.4, q: 0.7, width: 4 });
    expect(r.bandsL[1]).toEqual({ type: 1, mode: 6, slope: 0, freq: 170, gain: -1.9, q: 1.47, width: 4 });
    expect(r.bandsL[5]).toEqual({ type: 3, mode: 6, slope: 0, freq: 10000, gain: 2.2, q: 0.7, width: 4 });
  });

  it("12 dB/okt-os low pass (Q nélkül): APO-módú aluláteresztő, Q 0,707", () => {
    const r = opraEqToImport(eqById(SENN_EQ));
    expect(r.skipped).toEqual([]);
    expect(r.bandsL).toHaveLength(10);
    expect(r.bandsL[6]).toEqual({ type: 4, mode: 6, slope: 0, freq: 8000, gain: 0, q: 0.7071, width: 4 });
    expect(r.preamp).toBe(-10.3);
  });

  it("a 20 sávos beállítás teljesen átmegy (a motorkorlát 32)", () => {
    const r = opraEqToImport(eqById(DCA_EQ));
    expect(r.bandsL).toHaveLength(20);
    expect(r.skipped).toEqual([]);
  });

  it("24 dB/okt → BWC (Butterworth, q 0); 18 dB/okt és band_pass: megnevezve kimarad", () => {
    // A valódi beállítás módosított változata (a mostani adatbázisban ilyen sáv nincs, a séma megengedi)
    const base = eqById(SENN_EQ);
    const eq: OpraEq = {
      ...base,
      bands: [
        { type: "high_pass", frequency: 20, slope: 24 },
        { type: "low_pass", frequency: 16000, slope: 18 },
        { type: "band_pass", frequency: 1000, gainDb: 3, q: 1 },
        { type: "high_pass", frequency: 30, slope: 36, q: 1.2 },
        { type: "peak_dip", frequency: 1000, gainDb: 1 },
      ],
    };
    const r = opraEqToImport(eq);
    expect(r.bandsL).toEqual([{ type: 2, mode: 2, slope: 1, freq: 20, gain: 0, q: 0, width: 4 }]);
    expect(r.skipped.map((s) => [s.code, s.params])).toEqual([
      ["passSlope", { db: 18 }],
      ["type", { type: "band_pass" }],
      ["passSlopeQ", { db: 36 }],
      ["noQ", undefined],
    ]);
    expect(r.skipped[1]!.line).toContain("band_pass");
  });

  it("a motorkorlát fölötti sávok a lista végéről, megnevezve maradnak ki", () => {
    const base = eqById(DCA_EQ);
    const eq: OpraEq = { ...base, bands: [...base.bands, ...base.bands] }; // 40 sáv
    const r = opraEqToImport(eq);
    expect(r.bandsL).toHaveLength(MOTOR_MAX_EQ_BANDS);
    expect(r.skipped).toHaveLength(40 - MOTOR_MAX_EQ_BANDS);
    expect(r.skipped[0]).toMatchObject({ code: "max", params: { n: MOTOR_MAX_EQ_BANDS } });
  });

  it("a profilnév tartalmazza a szerzőt és a részleteket", () => {
    const idx = buildOpraIndex(parseOpraJsonl(SAMPLE));
    const eq = eqById(DCA_EQ);
    const p = idx.productById.get(eq.productId)!;
    expect(opraPresetName(idx.vendorById.get(p.vendorId), p, eq)).toBe(
      "Dan Clark Audio Aeon Flow Closed (oratory1990, Harman Target • AstelKern KANN 20 band EQ setting)"
    );
  });
});

describe("OPRA böngészés és keresés", () => {
  const idx = buildOpraIndex(parseOpraJsonl(SAMPLE));

  it("gyártószűrő és termékkeresés (több szó, kis- és nagybetű, ékezet nélkül)", () => {
    expect(filterOpraVendors(idx, "").map((v) => v.id)).toHaveLength(3);
    expect(filterOpraVendors(idx, "SENN").map((v) => v.id)).toEqual(["sennheiser"]);
    expect(searchOpraProducts(idx, "dan aeon").map((p) => p.id)).toEqual(["dan_clark_audio::aeon_flow_closed"]);
    expect(searchOpraProducts(idx, "momentum", "kiiboom")).toEqual([]);
    expect(searchOpraProducts(idx, "", "sennheiser").map((p) => p.name)).toEqual(["Momentum True Wireless"]);
    expect(opraFold("Kiiböom")).toBe("kiiboom");
  });

  it("termékenként a beállítások listája", () => {
    expect(idx.eqsByProduct.get("kiiboom::evoke")!.map((e) => e.author)).toEqual(["AutoEQ"]);
    expect(idx.productsByVendor.get("dan_clark_audio")).toHaveLength(1);
  });
});

describe("OPRA letöltés (csak kattintásra hívva)", () => {
  it("a valódi URL-ről, folyamként olvasva dolgozza fel, a haladást jelzi", async () => {
    const urls: string[] = [];
    const progress: number[] = [];
    const fake = (async (url: string) => {
      urls.push(url);
      return new Response(SAMPLE, { status: 200 });
    }) as unknown as typeof fetch;
    const db = await downloadOpraDb((b) => progress.push(b), fake);
    expect(urls).toEqual([OPRA_DB_URL]);
    expect(db.eqs).toHaveLength(3);
    expect(progress.length).toBeGreaterThan(0);
    expect(progress[progress.length - 1]).toBe(new TextEncoder().encode(SAMPLE).byteLength);
  });

  it("HTTP-hiba és hálózati hiba: valós hibaosztály, nincs tartalék adat", async () => {
    const notFound = (async () => new Response("404: Not Found", { status: 404 })) as unknown as typeof fetch;
    await expect(downloadOpraDb(undefined, notFound)).rejects.toMatchObject({ kind: "http", status: 404 });
    const offline = (async () => {
      throw new TypeError("Failed to fetch");
    }) as unknown as typeof fetch;
    await expect(downloadOpraDb(undefined, offline)).rejects.toMatchObject({ kind: "network" });
  });

  it("IndexedDB nélkül a mentés és a beolvasás csendben nem sikerül (a felület ezt kiírja)", async () => {
    // A jsdom-ban nincs IndexedDB: ugyanez az út, ha a WebView tiltja
    expect(typeof indexedDB).toBe("undefined");
    expect(await writeOpraCache(parseOpraJsonl(SAMPLE), "2026-12-13T12:00:00.000Z")).toBe(false);
    expect(await readOpraCache()).toBeNull();
  });
});

/** Legkisebb, fejlécében érvényes PNG (aláírás + IHDR, 1590 × 628, mint a valódi logó). */
function fakePng(width = 1590, height = 628): ArrayBuffer {
  const b = new Uint8Array(45);
  b.set([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a], 0);
  b.set([0, 0, 0, 13], 8);
  b.set([0x49, 0x48, 0x44, 0x52], 12); // "IHDR"
  const dv = new DataView(b.buffer);
  dv.setUint32(16, width);
  dv.setUint32(20, height);
  b.set([8, 6, 0, 0, 0], 24);
  return b.buffer;
}

describe("OPRA-logó (kattintásra, az adatbázissal együtt)", () => {
  it("PNG-fejléc ellenőrzése: érvényes, HTML-hibaoldal, üres, csonka, képtelen méret", () => {
    expect(pngSize(fakePng())).toEqual({ width: 1590, height: 628 });
    expect(pngSize(new TextEncoder().encode("<html>404: Not Found</html>                ").buffer)).toBeNull();
    expect(pngSize(new ArrayBuffer(0))).toBeNull();
    expect(pngSize(fakePng().slice(0, 20))).toBeNull();
    expect(pngSize(fakePng(0, 628))).toBeNull();
  });

  it("sikeres letöltés: a valódi logó-URL-ről, a PNG adatai változatlanul", async () => {
    const urls: string[] = [];
    const png = fakePng();
    const fake = (async (url: string) => {
      urls.push(url);
      return new Response(png, { status: 200, headers: { "Content-Type": "image/png" } });
    }) as unknown as typeof fetch;
    const got = await downloadOpraLogo(fake);
    expect(urls).toEqual([OPRA_LOGO_URL]);
    expect(got).not.toBeNull();
    expect(new Uint8Array(got!)).toEqual(new Uint8Array(png));
  });

  it("sikertelen letöltés: 404, hálózati hiba, nem PNG, túl nagy válasz → null (nincs hamis kép)", async () => {
    const respond = (body: BodyInit, status = 200) =>
      (async () => new Response(body, { status })) as unknown as typeof fetch;
    expect(await downloadOpraLogo(respond("404: Not Found", 404))).toBeNull();
    expect(await downloadOpraLogo(respond("<html>captive portal</html>"))).toBeNull();
    expect(await downloadOpraLogo(respond(new ArrayBuffer(0)))).toBeNull();
    const huge = new Uint8Array(OPRA_LOGO_MAX_BYTES + 1);
    huge.set(new Uint8Array(fakePng()), 0);
    expect(await downloadOpraLogo(respond(huge))).toBeNull();
    const offline = (async () => {
      throw new TypeError("Failed to fetch");
    }) as unknown as typeof fetch;
    expect(await downloadOpraLogo(offline)).toBeNull();
  });

  it("IndexedDB nélkül a logó mentése és beolvasása nem sikerül; érvénytelen adat be sem kerül", async () => {
    expect(await writeOpraLogoCache(fakePng())).toBe(false);
    expect(await writeOpraLogoCache(new ArrayBuffer(8))).toBe(false);
    expect(await readOpraLogoCache()).toBeNull();
  });
});

describe("OPRA-beállítás alkalmazása a meglévő import úton", () => {
  beforeEach(() => {
    sentMessages.length = 0;
  });

  it("set_eq a sávokkal és a profil preampjével, save_presets a profilnévvel", async () => {
    const idx = buildOpraIndex(parseOpraJsonl(SAMPLE));
    const eq = eqById(SENN_EQ);
    const p = idx.productById.get(eq.productId)!;
    const name = opraPresetName(idx.vendorById.get(p.vendorId), p, eq);
    const res = await applyImportedConfig(opraEqToImport(eq), {
      resetOtherModules: false,
      kind: "autoeq",
      presetName: name,
    });
    expect(res.ok).toBe(true);
    expect(res.finalPreamp).toBe(-10.3);
    expect(res.preampSource).toBe("factory");
    expect(res.savedPresetName).toBe("Sennheiser Momentum True Wireless (oratory1990, Harman Target)");

    const setEq = sentMessages.find((m) => m.type === "set_eq")!;
    expect(setEq.preamp).toBe(-10.3);
    expect(setEq.split).toBe(0);
    const bands = setEq.bands as Array<Record<string, number>>;
    expect(bands).toHaveLength(10);
    expect(bands[6]).toMatchObject({ type: 4, mode: 6, freq: 8000, q: 0.7071 });

    const save = sentMessages.find((m) => m.type === "save_presets")!;
    const doc = JSON.parse(save.data as string) as { active: string; presets: Record<string, { kind: string }> };
    expect(doc.active).toBe(res.savedPresetName);
    expect(doc.presets[res.savedPresetName!]!.kind).toBe("autoeq");
  });
});
