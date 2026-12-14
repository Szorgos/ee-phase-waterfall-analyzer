/**
 * Saját célgörbe-tár és -szerkesztő logikája: tár (CRUD, korlát, verziók), import/export oda-vissza, a paraméteres
 * összetevők egyezése az összetett céllal, pontszerkesztés, sütés és visszavonás. Csak kitalált (szintetikus) görbék.
 */
import { beforeEach, describe, expect, it } from "vitest";
import {
  historyCommitFrom,
  historyInit,
  historyPush,
  historyRedo,
  historyReplace,
  historyUndo,
  HISTORY_LIMIT,
} from "@/dsp/editHistory";
import { interpolateLogF, makeLogGrid, peakBand, shelfBand, type FrCurve } from "@/dsp/headphoneTarget";
import { computeHeadphoneCorrection, evalBandsDb } from "@/dsp/peqFit";
import {
  addPoint,
  alignCurve,
  bakeTarget,
  basePoints,
  componentsAreNeutral,
  createTargetDoc,
  evaluateTarget,
  exportTarget,
  importTargetText,
  loadTargetLibrary,
  movePoint,
  neutralComponents,
  removePoint,
  resampleCurve,
  saveTargetLibrary,
  smoothCurve,
  TARGET_EVAL_RATE,
  TARGET_LIBRARY_FORMAT,
  TARGET_LIBRARY_KEY,
  TARGET_LIBRARY_MAX_ITEMS,
  targetExportFileName,
  targetGrid,
  targetKindFromMeta,
  targetToCurve,
  uniqueTargetName,
  validateTargetDoc,
  type TargetComponents,
  type TargetCurveDoc,
} from "@/dsp/targetLibrary";
import { useTargetLibrary } from "@/store/targetLibraryStore";

const bump = (f: number, f0: number, g: number, w: number) => g * Math.exp(-Math.pow(Math.log2(f / f0) / w, 2));

/** Kitalált alapgörbe: 60 pont 20 Hz – 20 kHz, enyhe mélykiemelés és 3 kHz-es csúcs. */
function synthBase(offset = 0): FrCurve {
  const freq = makeLogGrid(20, 20000, 6);
  return { freq, db: freq.map((f) => offset + bump(f, 60, 4, 1.2) + bump(f, 3000, 7, 0.8)) };
}

const COMPONENTS: TargetComponents = {
  tiltDbPerOct: -0.6,
  tiltRefHz: 1000,
  bassShelf: { gainDb: 3.5, freqHz: 110, q: 0.7 },
  trebleShelf: { gainDb: -2, freqHz: 9000, q: 0.8 },
  peaks: [
    { freqHz: 2500, gainDb: 2.5, q: 1.4 },
    { freqHz: 6200, gainDb: -3, q: 4 },
  ],
};

function doc(name: string, extra: Partial<TargetCurveDoc["meta"]> = {}): TargetCurveDoc {
  return createTargetDoc({ name, author: "Teszt Elek", description: "kitalált", ...extra }, synthBase(), structuredClone(COMPONENTS), "2026-12-07T10:00:00.000Z");
}

/** Egyszerű tár, amelynek `setItem`-je a megadott hibát dobja. */
function throwingStorage(err: Error): Storage {
  const m = new Map<string, string>();
  return {
    get length() {
      return m.size;
    },
    clear: () => m.clear(),
    getItem: (k) => m.get(k) ?? null,
    key: (i) => [...m.keys()][i] ?? null,
    removeItem: (k) => void m.delete(k),
    setItem: () => {
      throw err;
    },
  };
}

beforeEach(() => {
  localStorage.clear();
  useTargetLibrary.setState({ loaded: false, items: [], unreadable: [], readOnly: false, problem: null, chars: 0 });
});

describe("célgörbe-tár: mentés, beolvasás, korlátok, verziók", () => {
  it("CRUD a valódi zustand-tárral és a localStorage-dzsel", () => {
    const lib = useTargetLibrary.getState();
    lib.reload();
    const a = doc("A cél");
    const b = doc("B cél", { rig: "5128", form: "in-ear" });
    expect(useTargetLibrary.getState().upsert(a).ok).toBe(true);
    expect(useTargetLibrary.getState().upsert(b).ok).toBe(true);
    // Újraolvasás a tárból: ugyanaz a két görbe, ugyanazzal a tartalommal.
    useTargetLibrary.getState().reload();
    let items = useTargetLibrary.getState().items;
    expect(items.map((d) => d.meta.name)).toEqual(["A cél", "B cél"]);
    expect(items[1]!.meta.rig).toBe("5128");
    expect(items[0]!.components).toEqual(COMPONENTS);
    expect(evaluateTarget(items[0]!)).toEqual(evaluateTarget(a).map((v) => expect.closeTo(v, 3)));
    // Módosítás (azonos id): csere, nem új elem.
    expect(useTargetLibrary.getState().upsert({ ...a, meta: { ...a.meta, name: "A2" } }).ok).toBe(true);
    useTargetLibrary.getState().reload();
    items = useTargetLibrary.getState().items;
    expect(items.map((d) => d.meta.name)).toEqual(["A2", "B cél"]);
    // Törlés
    expect(useTargetLibrary.getState().remove(a.id).ok).toBe(true);
    useTargetLibrary.getState().reload();
    expect(useTargetLibrary.getState().items.map((d) => d.id)).toEqual([b.id]);
  });

  it("ha betelne, igaz hibát ad, és a korábbi tartalom változatlan marad", () => {
    const a = doc("Első");
    expect(saveTargetLibrary([a]).ok).toBe(true);
    const before = localStorage.getItem(TARGET_LIBRARY_KEY);
    const r = saveTargetLibrary([a, doc("Második")], [], localStorage, before!.length + 100);
    expect(r).toEqual({ ok: false, error: "library_full", chars: expect.any(Number) });
    expect(r.chars).toBeGreaterThan(before!.length + 100);
    expect(localStorage.getItem(TARGET_LIBRARY_KEY)).toBe(before);

    const many = Array.from({ length: TARGET_LIBRARY_MAX_ITEMS + 1 }, (_, i) => createTargetDoc({ name: `g${i}` }));
    expect(saveTargetLibrary(many)).toMatchObject({ ok: false, error: "too_many" });
    expect(localStorage.getItem(TARGET_LIBRARY_KEY)).toBe(before);

    const quota = new Error("tele");
    quota.name = "QuotaExceededError";
    expect(saveTargetLibrary([a], [], throwingStorage(quota))).toMatchObject({ ok: false, error: "storage_full" });
    expect(saveTargetLibrary([a], [], throwingStorage(new Error("más")))).toMatchObject({ ok: false, error: "unavailable" });
  });

  it("verziós beolvasás: újabb tárat csak olvas, a sérültet nem írja felül, a hibás elemet megőrzi", () => {
    const a = doc("Régi");
    // Újabb (v2) tár: olvasható, de a mentés tiltva, és a tartalom nem íródik felül.
    const v2 = JSON.stringify({ format: TARGET_LIBRARY_FORMAT, v: 2, items: [{ ...a, jovobeliMezo: 1 }] });
    localStorage.setItem(TARGET_LIBRARY_KEY, v2);
    const r = loadTargetLibrary();
    expect(r).toMatchObject({ readOnly: true, problem: "newer_version" });
    expect(r.items.map((d) => d.meta.name)).toEqual(["Régi"]);
    useTargetLibrary.getState().reload();
    expect(useTargetLibrary.getState().upsert(doc("Új"))).toMatchObject({ ok: false, error: "read_only" });
    expect(localStorage.getItem(TARGET_LIBRARY_KEY)).toBe(v2);

    // Sérült tár
    localStorage.setItem(TARGET_LIBRARY_KEY, "{nem json");
    expect(loadTargetLibrary()).toMatchObject({ readOnly: true, problem: "corrupt", items: [] });
    localStorage.setItem(TARGET_LIBRARY_KEY, JSON.stringify({ format: "valami", v: 1, items: [] }));
    expect(loadTargetLibrary()).toMatchObject({ readOnly: true, problem: "corrupt" });

    // v1, egy hibás elemmel és egy hiányos (régebbi) elemmel: a hiányzó mezők alapértéket kapnak, a hibás megmarad.
    const broken = { id: "x", meta: { name: "Rossz" }, base: { freq: [100, 50], db: [0, 1] } };
    const sparse = { id: "s1", meta: { name: "Hiányos" }, base: null };
    localStorage.setItem(TARGET_LIBRARY_KEY, JSON.stringify({ format: TARGET_LIBRARY_FORMAT, v: 1, items: [sparse, broken] }));
    useTargetLibrary.getState().reload();
    const st = useTargetLibrary.getState();
    expect(st.readOnly).toBe(false);
    expect(st.items).toHaveLength(1);
    expect(st.items[0]!.components).toEqual(neutralComponents());
    expect(st.items[0]!.meta).toMatchObject({ rig: "unknown", form: "unknown", license: "", author: "" });
    expect(st.unreadable).toEqual([broken]);
    expect(st.upsert(doc("Harmadik")).ok).toBe(true);
    const saved = JSON.parse(localStorage.getItem(TARGET_LIBRARY_KEY)!) as { items: unknown[] };
    expect(saved.items).toHaveLength(3);
    expect(saved.items).toContainEqual(broken);
  });

  it("szabad név sorszámmal; a licenc alapból üres", () => {
    const items = [doc("Cél"), doc("Cél (2)")];
    expect(uniqueTargetName("cél", items)).toBe("cél (3)");
    expect(uniqueTargetName("Más", items)).toBe("Más");
    expect(createTargetDoc({ name: "x" }).meta.license).toBe("");
  });

  it("kind mező: a régi kind nélküli bejegyzés form alapján töltődik, a room fajta oda-vissza mentődik", () => {
    const legacyOver = { id: "leg1", meta: { name: "Régi fejhallgató", form: "over-ear" }, base: null };
    const legacyIem = { id: "leg2", meta: { name: "Régi fülhallgató", form: "in-ear" }, base: null };
    const legacyBud = { id: "leg3", meta: { name: "Régi earbud", form: "earbud" }, base: null };
    const legacyUnk = { id: "leg4", meta: { name: "Régi ismeretlen", form: "unknown" }, base: null };
    const roomDoc = createTargetDoc({ name: "Saját szobacél", kind: "room", form: "unknown" }, null);

    localStorage.setItem(
      TARGET_LIBRARY_KEY,
      JSON.stringify({ format: TARGET_LIBRARY_FORMAT, v: 1, items: [legacyOver, legacyIem, legacyBud, legacyUnk] })
    );
    useTargetLibrary.getState().reload();
    const loaded = useTargetLibrary.getState().items;
    expect(loaded).toHaveLength(4);
    expect(loaded[0]!.meta.kind).toBeUndefined();
    expect(targetKindFromMeta(loaded[0]!.meta)).toBe("headphone");
    expect(targetKindFromMeta(loaded[1]!.meta)).toBe("iem");
    expect(targetKindFromMeta(loaded[2]!.meta)).toBe("iem");
    expect(targetKindFromMeta(loaded[3]!.meta)).toBe("headphone");

    // room fajta oda-vissza mentés és JSON export/import
    expect(useTargetLibrary.getState().upsert(roomDoc).ok).toBe(true);
    useTargetLibrary.getState().reload();
    const savedRoom = useTargetLibrary.getState().items.find((d) => d.id === roomDoc.id);
    expect(savedRoom?.meta.kind).toBe("room");
    expect(targetKindFromMeta(savedRoom!.meta)).toBe("room");

    const exported = exportTarget(roomDoc, "json");
    const imported = importTargetText(exported.text, exported.fileName, "1k");
    expect(imported.ok).toBe(true);
    if (imported.ok) {
      expect(imported.doc.meta.kind).toBe("room");
      expect(targetKindFromMeta(imported.doc.meta)).toBe("room");
    }
  });
});

describe("célgörbe import és export", () => {
  it("saját JSON oda-vissza: adatlap, alapgörbe és összetevők változatlanok, új azonosítóval", () => {
    const a = doc("Stúdió cél / v1", { license: "CC BY 4.0", source: "saját mérés", rig: "gras", form: "over-ear" });
    const { fileName, text } = exportTarget(a, "json");
    expect(fileName).toBe("Stúdió cél _ v1.aqulify-target.json");
    const obj = JSON.parse(text) as Record<string, unknown>;
    expect(obj).toMatchObject({ format: "aqulify-target", version: 1 });
    // A kiszámolt görbe is benne van (más programoknak).
    expect((obj.curve as FrCurve).freq).toHaveLength(targetGrid().length);
    const r = importTargetText(text, fileName, "1k");
    expect(r.ok).toBe(true);
    if (!r.ok) return;
    expect(r.doc.id).not.toBe(a.id);
    expect(r.doc.meta).toEqual(a.meta);
    expect(r.doc.components).toEqual(a.components);
    expect(r.doc.base).toEqual(a.base);
  });

  it.each(["csv", "txt"] as const)("%s oda-vissza: a kiszámolt görbe 0,01 dB-en belül, a választott szintillesztéssel", (kind) => {
    const a = doc("Kitalált cél");
    const { fileName, text } = exportTarget(a, kind);
    expect(fileName).toBe(kind === "csv" ? "Kitalált cél.autoeq.csv" : "Kitalált cél.house-curve.txt");
    if (kind === "csv") expect(text.split("\n")[0]).toBe("frequency,raw");
    else expect(text.startsWith("* Kitalált cél\n")).toBe(true);
    const curve = targetToCurve(a);
    const at1k = interpolateLogF(curve, [1000])[0]!;
    for (const align of ["1k", "band"] as const) {
      const r = importTargetText(text, fileName, align);
      expect(r.ok).toBe(true);
      if (!r.ok) return;
      expect(r.doc.meta.name).toBe("Kitalált cél");
      expect(r.doc.meta.source).toBe(fileName);
      expect(r.doc.meta.license).toBe("");
      const imp = r.doc.base!;
      expect(imp.freq).toHaveLength(curve.freq.length);
      if (align === "1k") {
        expect(interpolateLogF(imp, [1000])[0]!).toBeCloseTo(0, 2);
        imp.db.forEach((v, i) => expect(Math.abs(v - (curve.db[i]! - at1k))).toBeLessThan(0.011));
      } else {
        const grid = makeLogGrid();
        const vals = interpolateLogF(imp, grid).filter((_, i) => grid[i]! >= 200 && grid[i]! <= 4000);
        expect(vals.reduce((s, v) => s + v, 0) / vals.length).toBeCloseTo(0, 6);
      }
    }
  });

  it("Squiglink-féle kétoszlopos szöveg és AutoEq CSV import, és igaz hibakódok hibás fájlra", () => {
    const rows = makeLogGrid(20, 20000, 4).map((f) => `${f.toFixed(2)}\t${(bump(f, 3000, 6, 1) + 5).toFixed(2)}`);
    const sq = importTargetText(["Frequency\tdB", ...rows].join("\n"), "valami L.txt", "1k");
    expect(sq.ok && sq.doc.base!.freq.length).toBe(rows.length);
    const csv = importTargetText("frequency,raw,error\n" + rows.map((r) => r.replace("\t", ",") + ",0").join("\n"), "x.csv", "band");
    expect(csv.ok).toBe(true);

    const code = (text: string) => {
      const r = importTargetText(text, "f.txt", "1k");
      return r.ok ? "ok" : r.error.code;
    };
    expect(code("")).toBe("empty");
    expect(code("frequency,smoothed\n20,1\n")).toBe("no_raw_column");
    expect(code("20 1\n30 2\nharminc 4\n")).toBe("bad_value");
    expect(code("20 1\n30 2\n")).toBe("too_few_points");
    expect(code("{nem json")).toBe("bad_json");
    expect(code('{"format":"mas","version":1}')).toBe("wrong_format");
    expect(code('{"format":"aqulify-target","version":2,"meta":{"name":"a"}}')).toBe("newer_version");
    expect(code('{"format":"aqulify-target","version":1,"meta":{"name":""}}')).toBe("bad_data");
    expect(code('{"format":"aqulify-target","version":1,"meta":{"name":"a"},"base":{"freq":[1,2],"db":[0]}}')).toBe("bad_data");
    const bad = importTargetText("20 1\n30 2\n40 x\n", "rossz.txt", "1k");
    expect(bad).toEqual({ ok: false, error: { fileName: "rossz.txt", code: "bad_value", line: 3 } });
  });

  it("a fájlnév nem lehet veszélyes, és a formátum látszik rajta", () => {
    expect(targetExportFileName('a/b\\c:d*e?"f<g>h|i', "csv")).toBe("a_b_c_d_e_f_g_h_i.autoeq.csv");
    expect(targetExportFileName("..", "json")).toBe("target.aqulify-target.json");
    expect(targetExportFileName("  ", "txt")).toBe("target.house-curve.txt");
  });
});

describe("összetevők, sütés, pontszerkesztés", () => {
  it("az összetevők összege = alapgörbe + dőlés + az eqMath-szűrők válasza; csúcsok nélkül = az igazítás összetett célja", () => {
    const a = doc("Összeg");
    const grid = targetGrid();
    const filters = evalBandsDb(
      [shelfBand("low", COMPONENTS.bassShelf), shelfBand("high", COMPONENTS.trebleShelf), ...COMPONENTS.peaks.map(peakBand)],
      grid,
      TARGET_EVAL_RATE
    );
    const base = interpolateLogF(a.base!, grid);
    const expected = grid.map((f, i) => base[i]! + COMPONENTS.tiltDbPerOct * Math.log2(f / 1000) + filters[i]!);
    evaluateTarget(a, grid).forEach((v, i) => expect(v).toBeCloseTo(expected[i]!, 9));

    // Csúcsok nélkül ugyanaz, mint az 1. lépés összetett célja (computeHeadphoneCorrection.targetDb).
    const noPeaks = { ...a, components: { ...a.components, peaks: [] } };
    const { peaks: _p, ...composite } = noPeaks.components;
    const res = computeHeadphoneCorrection({
      measurement: { L: synthBase(80) },
      baseTarget: a.base,
      composite,
      sampleRate: TARGET_EVAL_RATE,
    });
    evaluateTarget(noPeaks, res.grid).forEach((v, i) => expect(v).toBeCloseTo(res.targetDb[i]!, 9));
  });

  it("sütés: egy pontsor, semleges összetevők, ugyanaz a görbe; a lapos alap is süthető", () => {
    for (const a of [doc("Süt"), { ...doc("Lapos"), base: null }]) {
      const baked = bakeTarget(a);
      expect(componentsAreNeutral(baked.components)).toBe(true);
      expect(baked.components.peaks).toEqual([]);
      expect(baked.components.bassShelf.freqHz).toBe(COMPONENTS.bassShelf.freqHz);
      expect(baked.base!.freq).toEqual(targetGrid());
      const before = evaluateTarget(a);
      evaluateTarget(baked).forEach((v, i) => expect(v).toBeCloseTo(before[i]!, 9));
    }
  });

  it("pont mozgatása, felvétele, törlése; simítás és ritkítás", () => {
    const c = basePoints(doc("P"));
    // A frekvencia a szomszédok közé szorul, a szint a tartományba.
    const m = movePoint(c, 5, c.freq[9]!, 99);
    expect(m.freq[5]!).toBeLessThan(c.freq[6]!);
    expect(m.freq[5]!).toBeGreaterThan(c.freq[4]!);
    expect(m.db[5]).toBe(40);
    expect(m.freq.filter((_, i) => i !== 5)).toEqual(c.freq.filter((_, i) => i !== 5));
    // Új pont: a görbe alakja nem változik.
    const r = addPoint(c, 1234);
    expect(r.index).toBeGreaterThan(0);
    expect(r.curve.freq).toHaveLength(c.freq.length + 1);
    const g = targetGrid();
    interpolateLogF(r.curve, g).forEach((v, i) => expect(v).toBeCloseTo(interpolateLogF(c, g)[i]!, 1));
    expect(addPoint(c, c.freq[3]! * 1.0005).index).toBe(-1);
    // Törlés: legalább két pont marad.
    expect(removePoint(c, 0).freq).toEqual(c.freq.slice(1));
    const two = { freq: [20, 20000], db: [0, 0] };
    expect(removePoint(two, 0)).toBe(two);
    // A lapos alap két pont, amely húzással pontsorrá válik.
    expect(basePoints({ ...doc("L"), base: null })).toEqual(two);
    // Simítás: egy keskeny tüske lapul.
    const spike = { freq: makeLogGrid(20, 20000, 24), db: [] as number[] };
    spike.db = spike.freq.map((f) => (Math.abs(Math.log2(f / 1000)) < 0.02 ? 10 : 0));
    const sm = smoothCurve(spike, 1 / 3);
    expect(Math.max(...sm.db)).toBeLessThan(2);
    // Ritkítás 1/3 oktávra: ~31 pont, az alak megmarad.
    const thin = resampleCurve(c, 3);
    expect(thin.freq.length).toBeGreaterThanOrEqual(30);
    expect(thin.freq.length).toBeLessThanOrEqual(32);
    expect(interpolateLogF(thin, [3000])[0]!).toBeCloseTo(interpolateLogF(c, [3000])[0]!, 0);
  });

  it("alignCurve: 1 kHz-en 0 dB, vagy a sávátlag 0 dB", () => {
    const c = synthBase(7);
    expect(interpolateLogF(alignCurve(c, "1k"), [1000])[0]!).toBeCloseTo(0, 9);
    const b = alignCurve(c, "band");
    const grid = makeLogGrid();
    const v = interpolateLogF(b, grid).filter((_, i) => grid[i]! >= 200 && grid[i]! <= 4000);
    expect(v.reduce((s, x) => s + x, 0) / v.length).toBeCloseTo(0, 9);
  });

  it("validateTargetDoc: hibás csúcs vagy nem növekvő frekvencia elutasítva", () => {
    expect(validateTargetDoc({ meta: { name: "a" }, components: { peaks: [{ freqHz: -1, gainDb: 1, q: 1 }] } })).toBeNull();
    expect(validateTargetDoc({ meta: { name: "a" }, base: { freq: [10, 10], db: [0, 0] } })).toBeNull();
    expect(validateTargetDoc({ meta: { name: "a" }, base: null })?.base).toBeNull();
  });
});

describe("visszavonás és újra", () => {
  it("lépések, összevonás, folyamatos művelet és korlát", () => {
    let h = historyInit(0);
    h = historyPush(h, 1, null, 1000);
    h = historyPush(h, 2, "csuszka", 1100);
    h = historyPush(h, 3, "csuszka", 1200); // összevonva az előzővel
    expect(h.past).toEqual([0, 1]);
    h = historyUndo(h);
    expect(h.present).toBe(1);
    h = historyRedo(h);
    expect(h.present).toBe(3);
    h = historyUndo(historyUndo(h));
    expect(h.present).toBe(0);
    expect(historyUndo(h)).toBe(h);
    // Új lépés után nincs újra.
    h = historyPush(h, 9);
    expect(h.future).toEqual([]);
    // Húzás: közben csere, a végén egyetlen lépés.
    const before = h.present;
    h = historyReplace(historyReplace(h, 10), 11);
    h = historyCommitFrom(h, before);
    expect(h.present).toBe(11);
    expect(historyUndo(h).present).toBe(9);
    // Változás nélküli húzás nem lesz lépés.
    expect(historyCommitFrom(h, h.present)).toBe(h);
    let big = historyInit(0);
    for (let i = 1; i <= HISTORY_LIMIT + 20; i++) big = historyPush(big, i);
    expect(big.past).toHaveLength(HISTORY_LIMIT);
  });
});
