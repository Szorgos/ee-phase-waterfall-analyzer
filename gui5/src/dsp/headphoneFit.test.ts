/**
 * Fejhallgató-korrekció: elemzők, log-rács és simítás, összetett cél, szintillesztés, PEQ-illesztő.
 * Minden tesztadat szintetikus (harmadik féltől származó mérés vagy célgörbe nincs benne). A mérőfej-leképezés tesztje
 * a `tests/headphone-rig-index.test.ts`-ben van (a valódi `autoeq_index.js`-t olvassa).
 */
import { describe, expect, it } from "vitest";
import { compileBands, computeAutoPreamp, evalCompiledAt } from "./eqMath";
import {
  buildCompositeTarget,
  FrParseError,
  HP_EQ_FILTER_MODE,
  interpolateLogF,
  levelAlignOffset,
  makeLogGrid,
  parseAutoEqCsv,
  parseFrequencyResponse,
  parseTwoColumnFr,
  shelfBand,
  smoothingWidthAt,
  smoothVariableOctave,
  type FrCurve,
} from "./headphoneTarget";
import {
  computeHeadphoneCorrection,
  defaultFitConstraints,
  evalBandsDb,
  fitPeq,
} from "./peqFit";
import type { EqBandPayload } from "@/ws/protocol";

function band(type: number, freq: number, gain: number, q: number): EqBandPayload {
  return { type, mode: HP_EQ_FILTER_MODE, slope: 0, freq, gain, q, width: 4 };
}

/** Az `eqMath` válasza közvetlenül (a teszt független hívása, nem az illesztő segédfüggvénye). */
function eqMathDb(bands: readonly EqBandPayload[], freqs: readonly number[], sr: number): number[] {
  const c = compileBands(bands, sr);
  return freqs.map((f) => evalCompiledAt(c, f, sr).magDb);
}

function expectParseError(fn: () => unknown, code: string): FrParseError {
  try {
    fn();
  } catch (e) {
    expect(e).toBeInstanceOf(FrParseError);
    expect((e as FrParseError).code).toBe(code);
    return e as FrParseError;
  }
  throw new Error(`Nem dobott hibát (várt: ${code})`);
}

function syntheticCsvRows(n: number): string {
  const rows: string[] = [];
  for (let i = 0; i < n; i++) {
    const f = 20 * Math.pow(1000, i / (n - 1));
    rows.push(`${f.toFixed(2)},${(Math.sin(i / 5) * 3).toFixed(2)},0.00,1.00`);
  }
  return rows.join("\n");
}

// ---------------------------------------------------------------- elemzők

describe("elemzők", () => {
  it("AutoEq results CSV: a `raw` oszlopot olvassa, a többit nem", () => {
    const csv =
      "frequency,raw,smoothed,error,error_smoothed,equalization,parametric_eq,fixed_band_eq,equalized_raw,equalized_smoothed,target\n" +
      Array.from({ length: 12 }, (_, i) => {
        const f = 20 * Math.pow(2, i);
        return `${f},${i * 0.5},99,99,99,99,99,99,99,99,99`;
      }).join("\n");
    const c = parseAutoEqCsv(csv);
    expect(c.freq.length).toBe(12);
    expect(c.freq[0]).toBe(20);
    expect(c.db[3]).toBeCloseTo(1.5, 12);
    expect(c.db.every((v) => v !== 99)).toBe(true);
  });

  it("AutoEq célgörbe-CSV (`frequency,raw` és `frequency,raw,error,target`)", () => {
    const a = parseAutoEqCsv("frequency,raw\n" + syntheticCsvRows(30).split("\n").map((l) => l.split(",").slice(0, 2).join(",")).join("\n"));
    expect(a.freq.length).toBe(30);
    const b = parseAutoEqCsv("﻿frequency,raw,error,target\r\n" + syntheticCsvRows(30).replace(/\n/g, "\r\n"));
    expect(b.freq.length).toBe(30);
    expect(b.db).toEqual(a.db);
  });

  it("AutoEq CSV hibás bemenet: egyértelmű hibakód", () => {
    expectParseError(() => parseAutoEqCsv(""), "empty");
    expectParseError(() => parseAutoEqCsv("\n  \n"), "empty");
    expectParseError(() => parseAutoEqCsv("frequency,raw\n"), "empty");
    expectParseError(() => parseAutoEqCsv("frequency,smoothed\n20,1\n"), "no_raw_column");
    expectParseError(() => parseAutoEqCsv("<html>404</html>"), "no_raw_column");
    const e = expectParseError(() => parseAutoEqCsv("frequency,raw\n20,1\n40,abc\n"), "bad_value");
    expect(e.line).toBe(3);
    expectParseError(() => parseAutoEqCsv("frequency,raw\n-20,1\n" + syntheticCsvRows(20)), "bad_value");
    expectParseError(() => parseAutoEqCsv("frequency,raw\n20,1\n40,2\n80,3\n"), "too_few_points");
  });

  it("2 oszlopos szöveg: mérőprogram-export megjegyzéssel, fejléccel, 3 oszloppal", () => {
    const rows = Array.from({ length: 20 }, (_, i) => `${(20 * Math.pow(2, i / 2)).toFixed(3)} ${(70 + i).toFixed(1)} ${-i * 3}`);
    const text = "* Measurement data (test export)\n* Source: test\nFreq(Hz) SPL(dB) Phase(degrees)\n" + rows.join("\n") + "\n";
    const c = parseTwoColumnFr(text);
    expect(c.freq.length).toBe(20);
    expect(c.db[0]).toBe(70);
    expect(c.db[19]).toBe(89);
  });

  it("2 oszlopos szöveg: tabulátor / pontosvessző tizedesvesszővel, rendezés, azonos frekvencia átlaga", () => {
    const lines = ["Frequency\tdB"];
    for (let i = 19; i >= 0; i--) lines.push(`${(100 + i * 50).toString()}\t${(i * 0.25).toFixed(2).replace(".", ",")}`);
    lines.push("100\t1,0"); // ismétlődő frekvencia: (0 + 1) / 2
    const c = parseTwoColumnFr(lines.join("\n"));
    expect(c.freq[0]).toBe(100);
    expect(c.db[0]).toBeCloseTo(0.5, 12);
    expect(c.freq.length).toBe(20);
    for (let i = 1; i < c.freq.length; i++) expect(c.freq[i]).toBeGreaterThan(c.freq[i - 1]!);
    const s = parseTwoColumnFr(lines.slice(1, 21).join("\n").replace(/\t/g, ";"));
    expect(s.freq.length).toBe(20);
  });

  it("2 oszlopos szöveg hibás bemenet", () => {
    expectParseError(() => parseTwoColumnFr(""), "empty");
    expectParseError(() => parseTwoColumnFr("* csak megjegyzés\n# és még egy\n"), "empty");
    expectParseError(() => parseTwoColumnFr("ez nem mérés\nhanem szöveg\n"), "empty");
    const ok = Array.from({ length: 12 }, (_, i) => `${100 * (i + 1)} 1`).join("\n");
    const e = expectParseError(() => parseTwoColumnFr(ok + "\nszemét sor\n"), "bad_value");
    expect(e.line).toBe(13);
    expectParseError(() => parseTwoColumnFr("0 1\n" + ok), "bad_value");
    expectParseError(() => parseTwoColumnFr("20 1\n40 2\n"), "too_few_points");
    expectParseError(() => parseTwoColumnFr("20 1e999\n" + ok), "bad_value");
  });

  it("automatikus formátumválasztás", () => {
    const csv = "frequency,raw,target\n" + syntheticCsvRows(15).split("\n").map((l) => l.split(",").slice(0, 3).join(",")).join("\n");
    expect(parseFrequencyResponse(csv).freq.length).toBe(15);
    const txt = Array.from({ length: 15 }, (_, i) => `${50 * (i + 1)}\t${i}`).join("\n");
    expect(parseFrequencyResponse(txt).db[14]).toBe(14);
    expectParseError(() => parseFrequencyResponse("frequency,foo\n1,2"), "no_raw_column");
  });
});

// ---------------------------------------------------------------- rács, interpoláció, simítás

describe("log-rács, interpoláció, simítás", () => {
  it("a rács végpontjai és sűrűsége", () => {
    const g = makeLogGrid(20, 20000, 24);
    expect(g[0]).toBe(20);
    expect(g[g.length - 1]).toBeCloseTo(20000, 6);
    expect(g.length).toBe(Math.ceil(Math.log2(1000) * 24) + 1);
    const ratio = g[1]! / g[0]!;
    expect(g[100]! / g[99]!).toBeCloseTo(ratio, 10);
    expect(() => makeLogGrid(0, 100)).toThrow(RangeError);
  });

  it("interpoláció log-f szerint, a tartományon kívül állandó", () => {
    const c: FrCurve = { freq: [100, 400], db: [0, 6] };
    const v = interpolateLogF(c, [50, 100, 200, 400, 1000]);
    expect(v[0]).toBe(0);
    expect(v[1]).toBe(0);
    expect(v[2]).toBeCloseTo(3, 12); // 200 Hz a 100 és 400 Hz log-középpontja
    expect(v[3]).toBe(6);
    expect(v[4]).toBe(6);
  });

  it("változó simítás: szélesség a paraméterek szerint, állandó görbe változatlan", () => {
    expect(smoothingWidthAt(100)).toBeCloseTo(1 / 12, 12);
    expect(smoothingWidthAt(15000)).toBeCloseTo(1 / 3, 12);
    const mid = smoothingWidthAt(Math.sqrt(1000 * 8000));
    expect(mid).toBeCloseTo((1 / 12 + 1 / 3) / 2, 12);
    const custom = { lowOctaves: 1 / 6, highOctaves: 1, transitionStartHz: 500, transitionEndHz: 2000 };
    expect(smoothingWidthAt(400, custom)).toBeCloseTo(1 / 6, 12);
    expect(smoothingWidthAt(3000, custom)).toBe(1);

    const g = makeLogGrid(20, 20000, 48);
    const flat = smoothVariableOctave(g, g.map(() => 3.5));
    for (const v of flat) expect(v).toBeCloseTo(3.5, 12);
  });

  it("változó simítás: keskeny csúcs fent jobban elsimul, mint lent", () => {
    const g = makeLogGrid(20, 20000, 48);
    const spike = (fc: number): number[] => g.map((f) => (Math.abs(Math.log2(f / fc)) < 1 / 48 ? 10 : 0));
    const lowIdx = g.findIndex((f) => f >= 200);
    const highIdx = g.findIndex((f) => f >= 12000);
    const sLow = smoothVariableOctave(g, spike(g[lowIdx]!));
    const sHigh = smoothVariableOctave(g, spike(g[highIdx]!));
    expect(sLow[lowIdx]!).toBeGreaterThan(sHigh[highIdx]! * 2.5);
    expect(sHigh[highIdx]!).toBeGreaterThan(0);
  });
});

// ---------------------------------------------------------------- összetett cél, szintillesztés

describe("összetett cél", () => {
  const g = makeLogGrid(20, 20000, 24);

  it("lapos + dőlés: 1 kHz-en 0, oktávonként a megadott dB", () => {
    const t = buildCompositeTarget([500, 1000, 2000, 8000], null, { tiltDbPerOct: -1 });
    expect(t[0]).toBeCloseTo(1, 12);
    expect(t[1]).toBeCloseTo(0, 12);
    expect(t[2]).toBeCloseTo(-1, 12);
    expect(t[3]).toBeCloseTo(-3, 12);
  });

  it("a polcok pontosan az eqMath válaszai (APO DR, a megadott fs-en)", () => {
    for (const sr of [44100, 48000, 96000]) {
      const opts = {
        bassShelf: { gainDb: 6, freqHz: 105, q: 0.7 },
        trebleShelf: { gainDb: -3, freqHz: 10000, q: 0.7 },
        sampleRate: sr,
      };
      const t = buildCompositeTarget(g, null, opts);
      const ref = eqMathDb(
        [band(5, 105, 6, 0.7), band(3, 10000, -3, 0.7)],
        g,
        sr
      );
      for (let i = 0; i < g.length; i++) expect(t[i]).toBeCloseTo(ref[i]!, 10);
      expect(t[0]!).toBeGreaterThan(5.5);
      expect(Math.abs(t[g.findIndex((f) => f >= 1000)]!)).toBeLessThan(0.3);
      expect(shelfBand("low", opts.bassShelf).mode).toBe(6);
    }
  });

  it("alapgörbe + dőlés + polc összeadódik", () => {
    const base: FrCurve = { freq: g, db: g.map((f) => Math.sin(Math.log2(f))) };
    const shelfOnly = buildCompositeTarget(g, null, { bassShelf: { gainDb: 4, freqHz: 100, q: 0.7 } });
    const t = buildCompositeTarget(g, base, { tiltDbPerOct: 0.5, bassShelf: { gainDb: 4, freqHz: 100, q: 0.7 } });
    for (let i = 0; i < g.length; i += 17) {
      const expected = base.db[i]! + 0.5 * Math.log2(g[i]! / 1000) + shelfOnly[i]!;
      expect(t[i]).toBeCloseTo(expected, 9);
    }
  });

  it("szintillesztés: legkisebb négyzetes eltolás csak 200 Hz – 4 kHz között", () => {
    const target = g.map((f) => -0.5 * Math.log2(f / 1000));
    const inBandMeas = (i: number): number => target[i]! + 5 + 0.4 * Math.sin(i * 1.3);
    const meas = g.map((f, i) => {
      if (f < 200) return target[i]! + 15; // a sávon kívüli eltérés nem számít
      if (f > 4000) return target[i]! - 20;
      return inBandMeas(i);
    });
    const off = levelAlignOffset(g, meas, target);
    // Ugyanaz az eredmény, ha a sávon kívüli részt a sávbelivel azonos jellegűre cseréljük
    const measClean = g.map((_, i) => inBandMeas(i));
    expect(off).toBeCloseTo(levelAlignOffset(g, measClean, target), 12);
    expect(Math.abs(off + 5)).toBeLessThan(0.05);
    // Legkisebb négyzetes optimum: mindkét irányú eltolás nagyobb hibát ad
    const sse = (o: number): number =>
      g.reduce((s, f, i) => (f >= 200 && f <= 4000 ? s + Math.pow(meas[i]! + o - target[i]!, 2) : s), 0);
    expect(sse(off)).toBeLessThan(sse(off + 0.01));
    expect(sse(off)).toBeLessThan(sse(off - 0.01));
    expect(() => levelAlignOffset([20, 30], [0, 0], [0, 0])).toThrow(RangeError);
  });
});

// ---------------------------------------------------------------- PEQ-illesztő

const KNOWN: EqBandPayload[] = [
  band(5, 90, 3, 0.7),
  band(1, 300, -4, 1.2),
  band(1, 1000, 2, 0.8),
  band(1, 2500, -3, 2.0),
  band(1, 5500, 3, 3.0),
];

// Az illesztés futásideje párhuzamos tesztfutásnál (CI, WSL) több másodperc is lehet.
describe("PEQ-illesztő", { timeout: 60000 }, () => {
  const g = makeLogGrid(20, 20000, 24);

  it("ismert szűrők inverzét visszahozza (fitPeq), 44,1 / 48 / 96 kHz-en", () => {
    for (const sr of [44100, 48000, 96000]) {
      const desired = eqMathDb(KNOWN, g, sr);
      const r = fitPeq(g, desired, sr, { useHighShelf: false });
      expect(r.residualRmsDb).toBeLessThan(0.3);
      expect(r.residualPeakDb).toBeLessThan(1.0);
      // A visszaadott válasz pontosan a sávok eqMath-válasza ugyanazon az fs-en
      const ref = eqMathDb(r.bands, g, sr);
      for (let i = 0; i < g.length; i++) expect(r.responseDb[i]).toBeCloseTo(ref[i]!, 9);
      expect(r.bands.every((b) => b.mode === 6 && b.slope === 0)).toBe(true);
      expect(r.bands[0]!.type).toBe(5);
    }
  });

  it("az illesztés az adott fs-hez tartozó eqMath-választ használja", () => {
    // Magas frekvenciás szűrő: a digitális válasz fs-függő (a Nyquist közelében „összenyomódik”).
    const hi = [band(1, 12000, -6, 1.5), band(1, 15000, -4, 4)];
    const res: Record<number, ReturnType<typeof fitPeq>> = {};
    for (const sr of [44100, 48000, 96000]) {
      res[sr] = fitPeq(g, eqMathDb(hi, g, sr), sr, { useHighShelf: false, trebleWeight: 1 });
      expect(res[sr]!.residualRmsDb).toBeLessThan(0.3);
    }
    // A 44,1 kHz-re illesztett sávok 96 kHz-en kiértékelve más választ adnak: az fs valóban számít.
    const b44 = res[44100]!.bands;
    const at44 = eqMathDb(b44, g, 44100);
    const at96 = eqMathDb(b44, g, 96000);
    const maxDiff = Math.max(...g.map((f, i) => (f < 16000 ? Math.abs(at44[i]! - at96[i]!) : 0)));
    expect(maxDiff).toBeGreaterThan(0.2);
  });

  it("a teljes út (mérés + cél → sávok) visszahozza az ismert szűrők inverzét", () => {
    for (const sr of [44100, 48000, 96000]) {
      const H = eqMathDb(KNOWN, g, sr);
      // nyers mérés = cél − ismert EQ (+ tetszőleges szint); a cél lapos + dőlés
      const target = buildCompositeTarget(g, null, { tiltDbPerOct: -0.8, sampleRate: sr });
      const meas: FrCurve = { freq: g, db: g.map((_, i) => target[i]! - H[i]! + 72) };
      const r = computeHeadphoneCorrection({
        measurement: { L: meas },
        baseTarget: null,
        composite: { tiltDbPerOct: -0.8 },
        sampleRate: sr,
        form: "over-ear",
        constraints: { useHighShelf: false },
      });
      expect(r.eqSplit).toBe(false);
      expect(r.channels[0]!.residualRmsDb).toBeLessThan(0.5);
      expect(r.channels[0]!.levelOffsetDb).toBeLessThan(-70);
      // A korrigált mérés a célhoz közel (200 Hz – 8 kHz)
      for (let i = 0; i < g.length; i++) {
        if (g[i]! < 200 || g[i]! > 8000) continue;
        expect(Math.abs(r.channels[0]!.correctedDb[i]! - r.targetDb[i]!)).toBeLessThan(1.0);
      }
      // A preamp a meglévő computeAutoPreamp eredménye ugyanazon az fs-en
      expect(r.preamp).toEqual(computeAutoPreamp(r.bands, [], false, sr));
      // Az EQ-válasz a sávok eqMath-válasza
      const ref = eqMathDb(r.bands, g, sr);
      for (let i = 0; i < g.length; i++) expect(r.channels[0]!.eqDb[i]).toBeCloseTo(ref[i]!, 9);
    }
  });

  it("korlátok: Q, emelés, magas tartomány, mélytartomány", () => {
    const sr = 48000;
    const c = defaultFitConstraints("over-ear");
    // Túlzó kívánság: +12 dB keskeny csúcs 1 kHz-en, +8 dB 13 kHz-en, +10 dB 25 Hz-en, −15 dB 4 kHz-en
    const desired = g.map((f) => {
      const o = (fc: number, bw: number): number => Math.exp(-Math.pow(Math.log2(f / fc) / bw, 2));
      return 12 * o(1000, 0.08) + 8 * o(13000, 0.3) + 10 * o(25, 0.5) - 15 * o(4000, 0.2);
    });
    const r = fitPeq(g, desired, sr, { maxPeaks: 10 });
    expect(r.bands.length).toBeLessThanOrEqual(1 + 1 + 10);
    const fMax = Math.min(c.fitMaxHz, c.nyquistFactor * sr);
    for (const b of r.bands) {
      expect(b.gain).toBeLessThanOrEqual(c.maxBoostDb + 1e-9);
      expect(b.gain).toBeGreaterThanOrEqual(-c.maxCutDb - 1e-9);
      if (b.type === 1) {
        expect(b.q).toBeGreaterThanOrEqual(c.peakQMin - 1e-9);
        expect(b.q).toBeLessThanOrEqual(c.peakQMax + 1e-9);
        expect(b.freq).toBeLessThanOrEqual(fMax + 0.05);
        if (b.freq > c.trebleLimitHz && b.gain > 0) {
          expect(b.gain).toBeLessThanOrEqual(c.trebleMaxBoostDb + 1e-9);
          expect(b.q).toBeLessThanOrEqual(c.trebleBoostMaxQ + 1e-9);
        }
        if (b.freq < c.subBassHz && b.gain > 0) expect(b.gain).toBeLessThanOrEqual(c.subBassMaxBoostDb + 1e-9);
      } else {
        expect(b.q).toBeGreaterThanOrEqual(c.shelfQMin - 1e-9);
        expect(b.q).toBeLessThanOrEqual(c.shelfQMax + 1e-9);
      }
      if (b.type === 3) expect(b.gain).toBeLessThanOrEqual(c.trebleMaxBoostDb + 1e-9);
    }
    // A teljes EQ-válasz sem lépi túl érdemben az emelési korlátokat (a büntetőtag puha: 0,5 dB tűrés)
    const resp = eqMathDb(r.bands, g, sr);
    for (let i = 0; i < g.length; i++) {
      const f = g[i]!;
      if (f > c.nyquistFactor * sr) continue;
      expect(resp[i]!).toBeLessThan(c.maxBoostDb + 0.5);
      if (f > c.trebleLimitHz) expect(resp[i]!).toBeLessThan(c.trebleMaxBoostDb + 0.5);
      if (f < c.subBassHz) expect(resp[i]!).toBeLessThan(c.subBassMaxBoostDb + 0.5);
    }
    const codes = r.warnings.map((w) => w.code);
    expect(codes).toContain("boost_limited");
    expect(codes).toContain("treble_boost_limited");
    expect(codes).toContain("sub_bass_boost_limited");
    expect(codes).toContain("sub_bass_boost");
    // A kívánt görbe a korlátokra van levágva
    for (let i = 0; i < g.length; i++) {
      if (g[i]! < c.subBassHz) expect(r.desiredDb[i]!).toBeLessThanOrEqual(c.subBassMaxBoostDb + 1e-9);
    }
  });

  it("IEM-nél magasabb a magas határ; a csúcsszűrők száma paraméter", () => {
    expect(defaultFitConstraints("in-ear").trebleLimitHz).toBeGreaterThan(defaultFitConstraints("over-ear").trebleLimitHz);
    const desired = g.map((f) => 3 * Math.sin(Math.log2(f) * 2.2));
    const r = fitPeq(g, desired, 48000, { maxPeaks: 4 });
    expect(r.bands.filter((b) => b.type === 1).length).toBeLessThanOrEqual(4);
    const noHs = fitPeq(g, desired, 48000, { maxPeaks: 4, useHighShelf: false });
    expect(noHs.bands.some((b) => b.type === 3)).toBe(false);
  });

  it("alacsony fs-nél az illesztési tartomány 0,45·fs-ig szűkül, és ezt jelzi", () => {
    const r = fitPeq(g, eqMathDb(KNOWN, g, 32000), 32000);
    expect(r.warnings.some((w) => w.code === "fit_range_limited_by_fs" && w.hz === 14400)).toBe(true);
    expect(r.bands.every((b) => b.freq <= 14400)).toBe(true);
  });

  it("lapos kívánság: nincs csúcsszűrő, nincs érdemi EQ", () => {
    const r = fitPeq(g, g.map(() => 0), 48000);
    expect(r.bands.filter((b) => b.type === 1).length).toBe(0);
    expect(Math.max(...r.responseDb.map(Math.abs))).toBeLessThan(0.1);
  });

  it("L/R: átlagolt mód egy készlet, külön mód két készlet (bandsR, eqSplit)", () => {
    const sr = 48000;
    const H = eqMathDb(KNOWN, g, sr);
    const L: FrCurve = { freq: g, db: g.map((_, i) => -H[i]!) };
    const dip = g.map((f) => -5 * Math.exp(-Math.pow(Math.log2(f / 3000) / 0.25, 2)));
    const R: FrCurve = { freq: g, db: g.map((_, i) => -H[i]! + dip[i]!) };
    const avg = computeHeadphoneCorrection({ measurement: { L, R }, baseTarget: null, sampleRate: sr });
    expect(avg.eqSplit).toBe(false);
    expect(avg.bandsR).toEqual([]);
    expect(avg.channels.map((c) => c.channel)).toEqual(["LR"]);

    const sep = computeHeadphoneCorrection({
      measurement: { L, R },
      baseTarget: null,
      sampleRate: sr,
      channelMode: "separate",
    });
    expect(sep.eqSplit).toBe(true);
    expect(sep.bandsR.length).toBeGreaterThan(0);
    expect(sep.channels.map((c) => c.channel)).toEqual(["L", "R"]);
    // A jobb csatorna 3 kHz-es völgyét a jobb EQ emeli, a balé nem
    const i3k = g.findIndex((f) => f >= 3000);
    const eqL = eqMathDb(sep.bands, g, sr)[i3k]!;
    const eqR = eqMathDb(sep.bandsR, g, sr)[i3k]!;
    expect(eqR - eqL).toBeGreaterThan(3);
    expect(sep.preamp).toEqual(computeAutoPreamp(sep.bands, sep.bandsR, true, sr));

    // Erősen eltérő csatornák átlagolt módban: figyelmeztetés
    const Rfar: FrCurve = { freq: g, db: g.map((f, i) => -H[i]! + 4 * Math.sin(Math.log2(f) * 3)) };
    const mis = computeHeadphoneCorrection({ measurement: { L, R: Rfar }, baseTarget: null, sampleRate: sr });
    expect(mis.warnings.some((w) => w.code === "lr_mismatch")).toBe(true);
  });

  it("külön módban a csatornák szintje külön illesztődik: tiszta +2 dB-es R ugyanazt az EQ-t kapja, mint az L", () => {
    const sr = 48000;
    const H = eqMathDb(KNOWN, g, sr);
    const L: FrCurve = { freq: g, db: g.map((_, i) => 70 - H[i]!) };
    const R: FrCurve = { freq: g, db: L.db.map((v) => v + 2) };
    const sep = computeHeadphoneCorrection({
      measurement: { L, R },
      baseTarget: null,
      sampleRate: sr,
      channelMode: "separate",
    });
    expect(sep.eqSplit).toBe(true);
    expect(sep.bands.length).toBeGreaterThan(0);
    expect(sep.bandsR).toEqual(sep.bands);
    const [cl, cr] = sep.channels;
    expect(cl!.levelOffsetDb - cr!.levelOffsetDb).toBeCloseTo(2, 9);
    for (let i = 0; i < g.length; i++) expect(cr!.eqDb[i]).toBeCloseTo(cl!.eqDb[i]!, 9);

    // Átlagolt módban egy közös eltolás van, az átlag görbéjéből
    const avg = computeHeadphoneCorrection({ measurement: { L, R }, baseTarget: null, sampleRate: sr });
    expect(avg.channels.length).toBe(1);
    expect(avg.channels[0]!.levelOffsetDb).toBeCloseTo(cl!.levelOffsetDb - 1, 9);
  });

  it("szűk mérés: a kiterjesztést jelzi", () => {
    const narrow: FrCurve = { freq: makeLogGrid(100, 10000, 12), db: makeLogGrid(100, 10000, 12).map(() => 0) };
    const r = computeHeadphoneCorrection({ measurement: { L: narrow }, baseTarget: null, sampleRate: 48000 });
    const ext = r.warnings.filter((w) => w.code === "measurement_range_extrapolated");
    expect(ext.map((w) => w.hz).sort((a, b) => a! - b!)).toEqual([100, 10000]);
  });

  it("evalBandsDb az eqMath válasza", () => {
    const v = evalBandsDb(KNOWN, g, 48000);
    const ref = eqMathDb(KNOWN, g, 48000);
    for (let i = 0; i < g.length; i++) expect(v[i]).toBeCloseTo(ref[i]!, 12);
  });
});
