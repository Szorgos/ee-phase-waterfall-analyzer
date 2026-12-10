/**
 * Automatikus teszt az import-mintafájlok és a VART-EREDMENYEK.md alapján.
 * Futtatás: node tests/test_import.js
 */

const fs = require('fs');
const path = require('path');
const {
  EqBand,
  ParsedConfig,
  parseApoText,
  parseCamillaDspYaml,
  parseCsvPoints,
  parseMicCalibration,
  reduceBands,
  exportApoConfig,
  exportApoConfigDetailed
} = require('../import_parser');

const DATA_DIR = path.join(__dirname, 'data', 'import');

let passed = 0;
let total = 0;

function assertEq(actual, expected, msg = "") {
  total++;
  if (actual !== expected) {
    throw new Error(`FAIL: ${msg} -> Elvárt: ${expected}, Kapott: ${actual}`);
  }
  passed++;
}

function assertApprox(actual, expected, tol = 0.15, msg = "") {
  total++;
  if (Math.abs(actual - expected) > tol) {
    throw new Error(`FAIL: ${msg} -> Elvárt: ~${expected} (tol ${tol}), Kapott: ${actual}`);
  }
  passed++;
}

console.log("=== Aqulify JavaScript Import & Band Reducer Tesztek ===");

// 1. 01-parametrikus.txt
console.log("Teszt 1: 01-parametrikus.txt");
const t1 = fs.readFileSync(path.join(DATA_DIR, "01-parametrikus.txt"), "utf8");
const p1 = parseApoText(t1);
assertApprox(p1.preamp, -6.2, 0.01, "01 Preamp");
assertEq(p1.bandsL.length, 4, "01 4 sáv L-en");
assertEq(p1.skipped.some(s => s[0].includes("OFF") || s[1].includes("OFF")), true, "01 OFF sor megnevezve kimaradt");

// 2. 02-szoba-bal-jobb.txt
console.log("Teszt 2: 02-szoba-bal-jobb.txt");
const t2 = fs.readFileSync(path.join(DATA_DIR, "02-szoba-bal-jobb.txt"), "utf8");
const p2 = parseApoText(t2);
assertApprox(p2.preamp, -5.0, 0.01, "02 Preamp");
assertEq(p2.eqSplit, true, "02 Külön bal/jobb EQ aktív");
assertApprox(p2.delayLMs, 0.35, 0.01, "02 L delay");
assertApprox(p2.delayRMs, 0.0, 0.01, "02 R delay");
assertEq(p2.bandsL.length, 4, "02 L sávok száma (3 PK + 1 HSC)");
assertEq(p2.bandsR.length, 3, "02 R sávok száma (2 PK + 1 HSC)");
assertApprox(p2.bandsL[0].freq, 42.0, 0.1, "02 L band 0 freq");
assertApprox(p2.bandsR[0].freq, 45.0, 0.1, "02 R band 0 freq");

// 3. 03-azonos-bal-jobb.txt
console.log("Teszt 3: 03-azonos-bal-jobb.txt");
const t3 = fs.readFileSync(path.join(DATA_DIR, "03-azonos-bal-jobb.txt"), "utf8");
const p3 = parseApoText(t3);
assertEq(p3.eqSplit, false, "03 Azonos bal/jobb sávoknál eqSplit hamis");
// Az „LS 6dB” elsőfokú polc; a motor csak másodfokút tud, ezért megnevezve kimarad (korábban csendben másodfokú lett)
assertEq(p3.bandsL.length, 1, "03 L sávok száma (a 6 dB-es polc kimarad)");
assertEq(p3.bandsR.length, 1, "03 R sávok száma (a 6 dB-es polc kimarad)");
assertApprox(p3.bandsL[0].freq, 60.0, 0.1, "03 PK 60 Hz");
assertEq(p3.skipped.length, 2, "03 mindkét csatorna LS 6dB sora megnevezve kimarad");
assertEq(p3.skipped.every(s => s[2] === "shelfFirstOrder"), true, "03 kód: skip.shelfFirstOrder");

// 4. 04-meredekseg.txt
console.log("Teszt 4: 04-meredekseg.txt");
const t4 = fs.readFileSync(path.join(DATA_DIR, "04-meredekseg.txt"), "utf8");
const p4 = parseApoText(t4);
assertEq(p4.bandsL.length, 4, "04 4 sáv betöltve (a HS 6dB elsőfokú polc megnevezve kimarad)");
assertEq(p4.skipped.length, 1, "04 egy sor kimarad");
assertEq(p4.skipped[0][2], "shelfFirstOrder", "04 a HS 6dB kódja skip.shelfFirstOrder");
assertApprox(p4.bandsL[0].freq, 25.0, 0.1, "04 HP 25");
assertApprox(p4.bandsL[1].freq, 18000.0, 1.0, "04 LP 18k");
assertApprox(p4.bandsL[2].freq, 80.0, 0.1, "04 LS 80");
assertApprox(p4.bandsL[3].freq, 30.0, 0.1, "04 HP 30");
// „HP 24 dB”: a motorban APO (6) módban a slope hatástalan (12 dB/okt), ezért BWC (2) mód, slope 1, q 0 (Butterworth).
// Korábban mode 6 + slope 3 lett belőle: az 12 dB/okt-val szólt, miközben az előnézet 24-et rajzolt.
assertEq(p4.bandsL[3].mode, 2, "04 HP 24 dB: BWC (BT) mód");
assertEq(p4.bandsL[3].slope, 1, "04 HP 24 dB: slope 1 (2 kaszkád = 4. rend)");
assertEq(p4.bandsL[3].q, 0, "04 HP 24 dB: q 0 (pontos Butterworth)");
assertEq(p4.bandsL[0].mode, 6, "04 HP meredekség nélkül: APO (DR) marad");
assertEq(p4.bandsL[0].slope, 0, "04 HP meredekség nélkül: slope 0");

// 4b. Felül- és aluláteresztő meredeksége (dB/okt) → a motor módja és slope-ja; a nem támogatott kimarad, kóddal
console.log("Teszt 4b: HP/LP meredekség");
/** A parser saját görbéjéből mért meredekség (dB/okt) f1 és f2 = f1/2 (HP) vagy 2·f1 (LP) között. */
function slopeOf(band, f1, f2) {
  return Math.abs(band.evalGainDb(f2) - band.evalGainDb(f1));
}
const slopeCases = [
  { line: "Filter: ON HP 24 dB Fc 100 Hz", type: 2, mode: 2, slope: 1, f1: 25, f2: 12.5, db: 24 },
  { line: "Filter: ON LP 24 dB Fc 500 Hz", type: 4, mode: 2, slope: 1, f1: 2000, f2: 4000, db: 24 },
  { line: "Filter: ON HP 36 dB Fc 100 Hz", type: 2, mode: 2, slope: 2, f1: 50, f2: 25, db: 36 },
  { line: "Filter: ON HP 48 dB Fc 100 Hz", type: 2, mode: 2, slope: 3, f1: 50, f2: 25, db: 48 },
  { line: "Filter: ON HP 12 dB Fc 100 Hz", type: 2, mode: 6, slope: 0, f1: 25, f2: 12.5, db: 12 },
  { line: "Filter: ON LP 24dB Fc 500 Hz Q 0.707", type: 4, mode: 2, slope: 1, f1: 2000, f2: 4000, db: 24 },
];
for (const c of slopeCases) {
  const p = parseApoText(c.line);
  assertEq(p.bandsL.length, 1, `${c.line}: betöltve`);
  assertEq(p.skipped.length, 0, `${c.line}: nincs kihagyás`);
  const b = p.bandsL[0];
  assertEq(b.type, c.type, `${c.line}: típus`);
  assertEq(b.mode, c.mode, `${c.line}: mód`);
  assertEq(b.slope, c.slope, `${c.line}: slope`);
  assertApprox(slopeOf(b, c.f1, c.f2), c.db, 0.5, `${c.line}: a parser görbéje ${c.db} dB/okt`);
}
for (const line of ["Filter: ON HP 18 dB Fc 100 Hz", "Filter: ON LP 6 dB Fc 5000 Hz", "Filter: ON HP 30 dB Fc 80 Hz"]) {
  const p = parseApoText(line);
  assertEq(p.bandsL.length, 0, `${line}: nem töltődik be (csendes közelítés tilos)`);
  assertEq(p.skipped.length, 1, `${line}: megnevezve kimarad`);
  assertEq(p.skipped[0][2], "passSlope", `${line}: fordítható kód (skip.passSlope)`);
  assertEq(p.skipped[0][1].includes("Nem támogatott meredekség"), true, `${line}: olvasható ok`);
}
{
  const p = parseApoText("Filter: ON HP 24 dB Fc 100 Hz Q 2.0");
  assertEq(p.bandsL.length, 0, "HP 24 dB egyedi Q-val: nem töltődik be");
  assertEq(p.skipped[0][2], "passSlopeQ", "HP 24 dB egyedi Q-val: kód skip.passSlopeQ");
  assertEq(p.skipped[0][3].db, 24, "HP 24 dB egyedi Q-val: a meredekség a paraméterben");
}
{
  // LS/HS 12dB: másodfokú polc, a korábbi leképezés (APO (DR), Q 0,707)
  const p = parseApoText("Filter: ON LS 12dB Fc 80 Hz Gain 3.0 dB");
  assertEq(p.bandsL[0].mode, 6, "LS 12dB: APO (DR) marad");
  assertApprox(p.bandsL[0].q, 0.7071, 1e-4, "LS 12dB: Q 0,707");
  assertEq(p.skipped.length, 0, "LS 12dB: nincs kihagyás");
}

// 4c. Polcok meredeksége: elsőfokú (6 dB) és ismeretlen kimarad okkal; LSC/HSC x dB → pontos Q (cookbook S)
console.log("Teszt 4c: polcmeredekség");
for (const [line, code] of [
  ["Filter: ON LS 6dB Fc 120 Hz Gain 2.0 dB", "shelfFirstOrder"],
  ["Filter: ON HS 6dB Fc 6000 Hz Gain -2.0 dB", "shelfFirstOrder"],
  ["Filter: ON LS 18dB Fc 120 Hz Gain 2.0 dB", "shelfSlope"],
  ["Filter: ON HS 24 dB Fc 6000 Hz Gain 3 dB", "shelfSlope"],
  ["Filter: ON LSC 120 dB Fc 100 Hz Gain 12 dB", "shelfSlope"], // S = 10: nincs valós Q
]) {
  const p = parseApoText(line);
  assertEq(p.bandsL.length, 0, `${line}: nem töltődik be (csendes másodfokú közelítés tilos)`);
  assertEq(p.skipped.length, 1, `${line}: megnevezve kimarad`);
  assertEq(p.skipped[0][2], code, `${line}: kód skip.${code}`);
  assertEq(p.skipped[0][1].length > 20, true, `${line}: olvasható ok`);
}
{
  // LSC 6 dB, +6 dB: S = 0,5 → 1/Q² = (A + 1/A)(1/S − 1) + 2, A = 10^(6/40)
  const A = Math.pow(10, 6 / 40);
  const wantQ = 1 / Math.sqrt((A + 1 / A) * (2 - 1) + 2);
  const p = parseApoText("Filter: ON LSC 6 dB Fc 300 Hz Gain 6.0 dB");
  assertEq(p.skipped.length, 0, "LSC 6 dB: betöltve");
  assertApprox(p.bandsL[0].q, wantQ, 1e-9, "LSC 6 dB: Q a cookbook S = 0,5 szerint");
  assertEq(p.bandsL[0].mode, 6, "LSC 6 dB: APO (DR)");
  const p12 = parseApoText("Filter: ON HSC 12 dB Fc 300 Hz Gain -4.0 dB");
  assertApprox(p12.bandsL[0].q, 0.7071, 1e-3, "HSC 12 dB: S = 1 → Q 0,707");
  const pq = parseApoText("Filter: ON LSC 6 dB Fc 300 Hz Gain 6.0 dB Q 0.9");
  assertApprox(pq.bandsL[0].q, 0.9, 1e-9, "LSC Q-val: a fájl Q-ja az érvényes");
}

// 4d. APO-export: a 24/36/48 dB-es (BWC) felül-/aluláteresztő kaszkádolt HPQ/LPQ-sorokkal megy ki, és visszaimportálva
// ugyanazt a görbét adja (a parser görbéje; a motorét a test_dsp és az élő teszt ellenőrzi)
console.log("Teszt 4d: export – visszaimport, meredekség");
for (const line of ["Filter: ON HP 24 dB Fc 80 Hz", "Filter: ON HP 48 dB Fc 80 Hz", "Filter: ON LP 24 dB Fc 6000 Hz",
                    "Filter: ON LP 48 dB Fc 6000 Hz", "Filter: ON HP 36 dB Fc 40 Hz"]) {
  const orig = parseApoText(line);
  const det = exportApoConfigDetailed(orig);
  assertEq(det.inexact.length, 0, `${line}: pontosan exportálható`);
  const back = parseApoText(det.text);
  const o = orig.bandsL[0];
  assertEq(back.skipped.length, 0, `${line}: visszaimport kihagyás nélkül`);
  assertEq(det.text.split("\n").filter(l => /^Filter \d+: ON (HPQ|LPQ) /.test(l)).length, o.slope + 1,
    `${line}: ${o.slope + 1} másodfokú szakasz a fájlban`);
  // A Butterworth-sorozat visszaimportálva egyetlen sáv lesz (egy sávhely), ugyanazokkal az adatokkal
  assertEq(back.bandsL.length, 1, `${line}: visszaimportálva egy sáv`);
  const r = back.bandsL[0];
  assertEq(r.type === o.type && r.mode === 2 && r.slope === o.slope && r.q === 0 && Math.abs(r.freq - o.freq) < 0.05,
    true, `${line}: visszaimportálva BWC, slope ${o.slope}, q 0, ugyanazon a frekvencián`);
  let maxDiff = 0;
  for (let i = 0; i <= 80; i++) {
    const f = 10 * Math.pow(2000, i / 80);
    const ref = o.evalGainDb(f);
    if (ref < -100) continue; // a parser görbéje −120 dB-nél le van vágva; a kaszkád ott a vágások összegét adja
    const sum = back.bandsL.reduce((s, b) => s + b.evalGainDb(f), 0);
    maxDiff = Math.max(maxDiff, Math.abs(sum - ref));
  }
  assertEq(maxDiff < 0.01, true, `${line}: visszaimportálva ugyanaz a görbe (legnagyobb eltérés ${maxDiff.toFixed(4)} dB)`);
}
{
  const t = exportApoConfig(parseApoText("Filter: ON HP 24 dB Fc 80 Hz"));
  assertEq(t.includes("Filter 1: ON HPQ Fc 80.0 Hz Q 0.541196\nFilter 2: ON HPQ Fc 80.0 Hz Q 1.306563\n"), true,
    "HP 24 dB export: két HPQ-sor a Butterworth Q-kkal");
  // Nem pontos: RLC módú felüláteresztő (a felület választható módja)
  const det = exportApoConfigDetailed({ preamp: 0, eqSplit: false,
    bands: [new EqBand(2, 40, 0, 0.5, 1, 0)], bandsL: [], bandsR: [] });
  assertEq(det.inexact.length, 1, "RLC HP: megnevezve nem pontos");
  assertEq(det.inexact[0].freq, 40, "RLC HP: a frekvenciája a listában");
}

// 4e. HPQ/LPQ-sorozat egyesítése: csak a pontos Butterworth-sorozat lesz egy sáv; minden más külön sáv marad
console.log("Teszt 4e: HPQ/LPQ-sorozat egyesítése");
{
  const F = (t, f, q) => `Filter: ON ${t} Fc ${f} Hz Q ${q}`;
  const merged = [
    ["fordított sorrend", [F("HPQ", 80, 1.306563), F("HPQ", 80, 0.541196)], 2, 1],
    ["3 tizedes Q", [F("LPQ", 6000, 0.541), F("LPQ", 6000, 1.307)], 4, 1],
    ["36 dB", [F("HPQ", 40, 0.517638), F("HPQ", 40, 0.707107), F("HPQ", 40, 1.931852)], 2, 2],
    ["48 dB, megjegyzéssel", [F("HPQ", 30, 0.509796), "# megjegyzés", F("HPQ", 30, 0.601345), F("HPQ", 30, 0.899976),
      F("HPQ", 30, 2.562915)], 2, 3],
  ];
  for (const [name, lines, type, slope] of merged) {
    const p = parseApoText(lines.join("\n"));
    assertEq(p.bandsL.length, 1, `egyesítés (${name}): egy sáv`);
    const b = p.bandsL[0];
    assertEq(b.type === type && b.mode === 2 && b.slope === slope && b.q === 0, true,
      `egyesítés (${name}): BWC, slope ${slope}, q 0`);
  }
  const separate = [
    ["eltérő Q", [F("HPQ", 80, 0.541196), F("HPQ", 80, 1.0)], 2],
    ["eltérő frekvencia", [F("HPQ", 80, 0.541196), F("HPQ", 81, 1.306563)], 2],
    ["közbeékelt szűrősor", [F("HPQ", 80, 0.541196), "Filter: ON PK Fc 1000 Hz Gain -2 dB Q 1.4", F("HPQ", 80, 1.306563)], 3],
    ["közbeékelt Preamp", [F("HPQ", 80, 0.541196), "Preamp: -3 dB", F("HPQ", 80, 1.306563)], 2],
    ["HPQ és LPQ", [F("HPQ", 80, 0.541196), F("LPQ", 80, 1.306563)], 2],
    ["5 azonos sor", [0, 1, 2, 3, 4].map(() => F("HPQ", 80, 0.707107)), 5],
    ["48 dB-es sorozat + 1 sor", [0.509796, 0.601345, 0.899976, 2.562915, 0.509796].map(q => F("HPQ", 30, q)), 5],
    ["egy sor", [F("HPQ", 80, 0.707107)], 1],
  ];
  for (const [name, lines, n] of separate) {
    const p = parseApoText(lines.join("\n"));
    assertEq(p.bandsL.length, n, `nincs egyesítés (${name}): ${n} sáv`);
    assertEq(p.bandsL.every(b => b.mode === 6), true, `nincs egyesítés (${name}): a sávok APO (DR) módúak`);
  }
  // Külön csatornán lévő sorok nem egyesülnek egymással
  const pc = parseApoText(["Channel: L", F("HPQ", 80, 0.541196), "Channel: R", F("HPQ", 80, 1.306563)].join("\n"));
  assertEq(pc.bandsL.length === 1 && pc.bandsR.length === 1 && pc.bandsL[0].mode === 6, true,
    "nincs egyesítés: a két sor más csatornán van");
  // Külön bal/jobb export oda-vissza: csatornánként egy sáv
  const lr = new ParsedConfig();
  lr.eqSplit = true;
  lr.bandsL = [new EqBand(2, 80, 0, 0, 3, 2)];
  lr.bandsR = [new EqBand(4, 6000, 0, 0, 1, 2)];
  const back = parseApoText(exportApoConfig(lr));
  assertEq(back.bandsL.length === 1 && back.bandsL[0].slope === 3 && back.bandsR.length === 1 &&
           back.bandsR[0].slope === 1 && back.bandsR[0].type === 4, true, "külön bal/jobb export oda-vissza: csatornánként egy sáv");
}

// 5. 05-grafikus.txt + Sávcsökkentő
console.log("Teszt 5: 05-grafikus.txt + Sávcsökkentő");
const t5 = fs.readFileSync(path.join(DATA_DIR, "05-grafikus.txt"), "utf8");
const p5 = parseApoText(t5);
assertEq(p5.points.length >= 50, true, "05 GraphicEQ pontok kinyerve");
const red = reduceBands(p5.points, 10);
assertEq(red.bands.length <= 10, true, "05 Redukált sávok száma <= 10");
assertEq(red.peakErr < 2.5, true, `05 Csúcs eltérés kicsi (${red.peakErr.toFixed(2)} dB)`);
assertEq(red.rmsErr < 1.0, true, `05 RMS eltérés kicsi (${red.rmsErr.toFixed(2)} dB)`);
console.log(`   -> Sávcsökkentő eredmény: ${red.bands.length} sáv, csúcs hiba: ${red.peakErr.toFixed(2)} dB, RMS: ${red.rmsErr.toFixed(2)} dB`);

// Helper fájlolvasó az Include és létezés tesztekhez
function readFileHelper(subPath, baseDir) {
  const full = path.join(baseDir, subPath);
  if (fs.existsSync(full)) {
    return fs.readFileSync(full, "utf8");
  }
  return null;
}

function checkFileExistsHelper(subPath, baseDir) {
  const full = path.join(baseDir, subPath);
  return fs.existsSync(full);
}

// 6. 06-include/fo.txt
console.log("Teszt 6: 06-include/fo.txt");
const dir6 = path.join(DATA_DIR, "06-include");
const t6_fo = fs.readFileSync(path.join(dir6, "fo.txt"), "utf8");
const p6_fo = parseApoText(t6_fo, { readFileFn: readFileHelper, basePath: dir6 });
assertApprox(p6_fo.preamp, -3.0, 0.01, "06 Preamp -3 dB");
assertEq(p6_fo.bandsL.length, 2, "06 2 sáv a két alfájlból");

// 7. 06-include/kilepo.txt (Path traversal védelem)
console.log("Teszt 7: 06-include/kilepo.txt");
const t6_kil = fs.readFileSync(path.join(dir6, "kilepo.txt"), "utf8");
const p6_kil = parseApoText(t6_kil, { readFileFn: readFileHelper, basePath: dir6 });
assertEq(p6_kil.bandsL.length, 0, "06 Kilépő: nincs betöltött sáv");
const escapeSkips = p6_kil.skipped.filter(s => s[1].includes("kilép") || s[1].includes("Tiltott"));
assertEq(escapeSkips.length, 3, "06 Mindhárom kilepo Include elutasítva");
// A kilépő út egyik írásmódja sem jut el a fájlolvasóig, és mind megnevezve marad ki
for (const inc of ["..\\..\\titkos.txt", "C:/Windows/win.ini", "C:win.ini", "\\Windows\\win.ini",
  "\\\\gep\\megosztas\\x.txt", "//gep/megosztas/x.txt", "\"../titkos.txt\""]) {
  const asked = [];
  const p = parseApoText(`Include: ${inc}\n`, { readFileFn: f => { asked.push(f); return null; }, basePath: dir6 });
  assertEq(asked.length, 0, `06 kilépő Include (${inc}): nem olvas fájlt`);
  assertEq(p.skipped.length === 1 && p.skipped[0][1].includes("Tiltott"), true, `06 kilépő Include (${inc}): megnevezve elutasítva`);
}

// 8. 06-include/kor-a.txt (Ciklusvédelem)
console.log("Teszt 8: 06-include/kor-a.txt");
const t6_kor = fs.readFileSync(path.join(dir6, "kor-a.txt"), "utf8");
const p6_kor = parseApoText(t6_kor, { readFileFn: readFileHelper, basePath: dir6, initialFile: "kor-a.txt" });
assertEq(p6_kor.bandsL.length, 1, "06 Ciklus: PK 100 betöltve");
const cycleSkips = p6_kor.skipped.filter(s => s[1].includes("Körkörös"));
assertEq(cycleSkips.length >= 1, true, "06 Körkörös hivatkozás felismerve");

// 9. 07-konvolucio/eq.txt
console.log("Teszt 9: 07-konvolucio/eq.txt");
const dir7 = path.join(DATA_DIR, "07-konvolucio");
const t7 = fs.readFileSync(path.join(dir7, "eq.txt"), "utf8");
const p7 = parseApoText(t7, { checkFileExists: checkFileExistsHelper, basePath: dir7 });
assertApprox(p7.preamp, -2.0, 0.01, "07 Preamp -2 dB");
assertEq(path.basename(p7.convL), "ir-bal.wav", "07 Bal IR fájl");
assertEq(path.basename(p7.convR), "ir-jobb.wav", "07 Jobb IR fájl");

// 10. 07-konvolucio/hianyzo.txt
console.log("Teszt 10: 07-konvolucio/hianyzo.txt");
const t7_hianyz = fs.readFileSync(path.join(dir7, "hianyzo.txt"), "utf8");
const p7_hianyz = parseApoText(t7_hianyz, { checkFileExists: checkFileExistsHelper, basePath: dir7 });
const missingSkips = p7_hianyz.skipped.filter(s => s[1].includes("nem található"));
assertEq(missingSkips.length >= 1, true, "07 Hiányzó fájl hibaüzenet");

// 11. 09-copy.txt
console.log("Teszt 11: 09-copy.txt");
const t9_copy = fs.readFileSync(path.join(DATA_DIR, "09-copy.txt"), "utf8");
const p9_copy = parseApoText(t9_copy);
assertEq(p9_copy.skipped.length, 1, "09 Copy: a csere sora megnevezve kimarad");
assertEq(p9_copy.skipped[0][0], "Copy: L=R R=L", "09 Copy: a kimaradt sor a Copy sor");
assertEq(p9_copy.skipped[0][2], "copySwap", "09 Copy: kód skip.copySwap");
assertEq(p9_copy.eqSplit, false, "09 Copy: csere nélkül a két oldal azonos");
assertEq(p9_copy.bandsL.length, 1, "09 Copy: PK 100 mindkét csatornán");
assertEq(p9_copy.bandsR.length, 1, "09 Copy: PK 100 mindkét csatornán");
// A kimaradó csere a bal és jobb oldal szűrőit sem cserélheti fel (a Copy előtti Channel-szűrők a helyükön maradnak)
const p9_before = parseApoText("Channel: L\nFilter 1: ON PK Fc 50 Hz Gain -1 dB Q 1\nDelay: 1 ms\nCopy: L=R R=L\n");
assertEq(p9_before.bandsL.length, 1, "09 Copy: a bal szűrő a bal oldalon marad");
assertEq(p9_before.bandsR.length, 0, "09 Copy: a jobb oldal üres marad");
assertEq(p9_before.delayLMs, 1, "09 Copy: a bal késleltetés a bal oldalon marad");
assertEq(p9_before.delayRMs, 0, "09 Copy: a jobb késleltetés 0 marad");

// 12. 09-copy-bonyolult.txt
console.log("Teszt 12: 09-copy-bonyolult.txt");
const t9_bony = fs.readFileSync(path.join(DATA_DIR, "09-copy-bonyolult.txt"), "utf8");
const p9_bony = parseApoText(t9_bony);
assertEq(p9_bony.skipped.some(s => s[1].includes("nem támogatott")), true, "09 Bonyolult keverés megnevezve kimaradt");
assertEq(p9_bony.bandsL.length, 1, "09 PK 100 betöltődött");

// 13. 09-egyeb-sorok.txt
console.log("Teszt 13: 09-egyeb-sorok.txt");
const t9_egy = fs.readFileSync(path.join(DATA_DIR, "09-egyeb-sorok.txt"), "utf8");
const p9_egy = parseApoText(t9_egy);
assertEq(p9_egy.bandsL.length, 1, "09 Egy sáv betöltve (PK 1000)");
assertEq(p9_egy.bandsL[0].freq, 1000.0, "09 PK 1000");
assertEq(p9_egy.skipped.length >= 4, true, "09 Device, Stage, Eval, XYZ megnevezve kimaradt");

// 14. 10-meres.csv
console.log("Teszt 14: 10-meres.csv");
const t10_m = fs.readFileSync(path.join(DATA_DIR, "10-meres.csv"), "utf8");
const pts10_m = parseCsvPoints(t10_m);
assertEq(pts10_m.length > 100, true, "10 Mérés: > 100 pont beolvasva");
let peakPt = pts10_m[0];
pts10_m.forEach(p => { if (p[1] > peakPt[1]) peakPt = p; });
assertApprox(peakPt[0], 45.0, 5.0, "10 Mérés csúcs ~45 Hz");
assertApprox(peakPt[1] - 75.0, 6.0, 0.5, "10 Mérés csúcs ~+6 dB a 75 dB alaphoz képest");

// 15. 10-mikrofon-kalibracio.txt (parseCsvPoints + parseMicCalibration szigorú ellenőrzés)
console.log("Teszt 15: 10-mikrofon-kalibracio.txt");
const t10_k = fs.readFileSync(path.join(DATA_DIR, "10-mikrofon-kalibracio.txt"), "utf8");
const pts10_k = parseCsvPoints(t10_k);
assertEq(pts10_k.length, 30, "10 Kalibráció adatpontok száma (fejléc nélkül 30)");
assertApprox(pts10_k[0][1], 0.8, 0.05, "10 Kalibráció 20 Hz +0.8 dB");
assertApprox(pts10_k[pts10_k.length - 1][1], -1.2, 0.05, "10 Kalibráció 16 kHz -1.2 dB");

const calRes = parseMicCalibration(t10_k);
assertEq(calRes.ok, true, "10 Kalibráció validálása sikeres");
assertEq(calRes.points.length, 30, "10 Kalibráció 30 pont (31 sorból az első idézőjeles fejléc)");
assertApprox(calRes.sensitivity, -38.2, 0.01, "10 Kalibráció Sens Factor kinyerve");
assertApprox(calRes.points[0].db, 0.8, 0.01, "10 Kalibráció 20 Hz +0.8 dB");
assertApprox(calRes.points[1].db, 0.8, 0.01, "10 Kalibráció 25.2 Hz +0.8 dB");
assertApprox(calRes.points[calRes.points.length - 1].db, -1.2, 0.01, "10 Kalibráció 16255 Hz -1.2 dB");
assertApprox(calRes.maxAbsDb, 1.2, 0.01, "10 Kalibráció max abs korrekció 1.2 dB");

// 16. 10-celgorbe.txt
console.log("Teszt 16: 10-celgorbe.txt");
const t10_c = fs.readFileSync(path.join(DATA_DIR, "10-celgorbe.txt"), "utf8");
const pts10_c = parseCsvPoints(t10_c);
assertEq(pts10_c.length, 6, "10 Célgörbe 6 pont");
assertApprox(pts10_c[0][1], 4.0, 0.1, "10 Célgörbe 20 Hz +4 dB");
assertApprox(pts10_c[pts10_c.length - 1][1], -4.0, 0.1, "10 Célgörbe 20 kHz -4 dB");

// 17. 11-camilladsp.yml
console.log("Teszt 17: 11-camilladsp.yml");
const t11 = fs.readFileSync(path.join(DATA_DIR, "11-camilladsp.yml"), "utf8");
const p11 = parseCamillaDspYaml(t11);
assertApprox(p11.preamp, -5.0, 0.01, "11 CamillaDSP Preamp -5 dB");
assertEq(p11.eqSplit, true, "11 CamillaDSP Split L/R");
assertApprox(p11.delayLMs, 0.35, 0.01, "11 CamillaDSP Delay L");
assertEq(p11.bandsL.length, 3, "11 CamillaDSP L sávok (HP 25, PK 44, HS 8000)");
assertEq(p11.bandsR.length, 3, "11 CamillaDSP R sávok (HP 25, PK 47, HS 8000)");
assertEq(p11.convL, "", "11 room_l nincs a pipeline-ban -> nem került be");

// 18. Export - Visszaimport teszt
console.log("Teszt 18: Export - Visszaimport");
const expText = exportApoConfig(p2);
const reimported = parseApoText(expText);
assertApprox(reimported.preamp, p2.preamp, 0.01, "Export-Import Preamp");
assertEq(reimported.bandsL.length, p2.bandsL.length, "Export-Import L sávok száma");
assertEq(reimported.bandsR.length, p2.bandsR.length, "Export-Import R sávok száma");
assertApprox(reimported.bandsL[0].freq, p2.bandsL[0].freq, 0.1, "Export-Import Band 0 Freq");

// 19. Mikrofon-kalibráció érvényesítési és formátumtesztek (hibás fájlok + elválasztók)
console.log("Teszt 19: Mikrofon-kalibráció hibás és speciális formák");
const calEmpty = parseMicCalibration("   \n# komment\n* csillag\n");
assertEq(calEmpty.ok, false, "Üres kalibrációs fájl elutasítva");
assertEq(calEmpty.points.length, 0, "Üresnél 0 pont töltődik");

const calTwoPts = parseMicCalibration("20 0.5\n1000 0.0\n");
assertEq(calTwoPts.ok, false, "2 pontos kalibrációs fájl elutasítva (< 3)");
assertEq(calTwoPts.error, "tooFewPoints", "2 pont hibakód");

const calDesc = parseMicCalibration("20 0.0\n2000 0.5\n500 -0.2\n");
assertEq(calDesc.ok, true, "Nem növekvő frekvencia rendezve elfogadva");
assertEq(calDesc.points.length, 3, "Rendezés után 3 pont");
assertApprox(calDesc.points[1].freq, 500.0, 0.01, "Rendezés után a 2. pont 500 Hz");
assertApprox(calDesc.points[2].freq, 2000.0, 0.01, "Rendezés után a 3. pont 2000 Hz");

const calText = parseMicCalibration("Ez egy sima szöveges dokumentum\nami nem tartalmaz méréseket.\nSemmi szám.\n");
assertEq(calText.ok, false, "Szöveges fájl elutasítva");
assertEq(calText.points.length, 0, "Szöveges fájlnál 0 pont töltődik");

const calRangeDb = parseMicCalibration("20 0.0\n1000 35.0\n10000 0.0\n");
assertEq(calRangeDb.ok, false, "|dB| > 30 elutasítva");
assertEq(calRangeDb.error, "outOfGainRange", "|dB| > 30 hibakód");

const calRangeFreq = parseMicCalibration("5 0.0\n1000 0.0\n10000 0.0\n");
assertEq(calRangeFreq.ok, false, "freq < 10 Hz elutasítva");
assertEq(calRangeFreq.error, "outOfFreqRange", "freq < 10 Hz hibakód");

const calSemiPhase = parseMicCalibration("* UMIK-1 90deg\n20.0;+0.80;15.2\n1000,0.00,0.0\n20000\t-1.20\t-10.5\n");
assertEq(calSemiPhase.ok, true, "Pontosvessző/vessző/tab + fázis elfogadva");
assertEq(calSemiPhase.points.length, 3, "3 pont elválasztókkal");
assertApprox(calSemiPhase.points[2].phase, -10.5, 0.01, "Fázis oszlop megőrizve");

// Tizedesvessző (európai táblázatkezelők exportja): pontosvessző vagy tabulátor mellett a vessző tizedesjel
const calDecComma = parseMicCalibration("20;0,8\n1000;0\n20000;-1,2\n");
assertEq(calDecComma.ok, true, "Pontosvessző + tizedesvessző elfogadva");
assertApprox(calDecComma.points[0].db, 0.8, 0.001, "20;0,8 → +0,8 dB (nem 0)");
assertApprox(calDecComma.points[2].db, -1.2, 0.001, "20000;-1,2 → −1,2 dB");
const calTabComma = parseMicCalibration("20\t0,8\t5,5\n1000\t0\t0\n20000\t-1,2\t-3\n");
assertApprox(calTabComma.points[0].db, 0.8, 0.001, "tab + tizedesvessző: +0,8 dB");
assertApprox(calTabComma.points[0].phase, 5.5, 0.001, "tab + tizedesvessző: fázis 5,5");
const csvDecComma = parseCsvPoints("45;6,0;10\n100;0,5;0\n");
assertApprox(csvDecComma[0][1], 6.0, 0.001, "mérési CSV: 45;6,0 → +6 dB");

// 20. Kalibrációs mintafájlok robusztussága (mikrofon-kal/)
console.log("Teszt 20: Mikrofon-kalibráció robusztusság (mikrofon-kal/)");
const CAL_DIR = path.join(DATA_DIR, "mikrofon-kal");

const k01 = parseMicCalibration(fs.readFileSync(path.join(CAL_DIR, "01-sens-nincs-nulla-90deg.txt"), "utf8"), "01-sens-nincs-nulla-90deg.txt");
assertEq(k01.ok, true, "k01 Sens Factor =-.7423dB elfogadva");
assertApprox(k01.sensitivity, -0.7423, 0.0005, "k01 érzékenység -.7423 kinyerve");
assertEq(k01.calAngle, 90, "k01 90° felismerve (nem 0°)");

const k02 = parseMicCalibration(fs.readFileSync(path.join(CAL_DIR, "02-bom-utf8.cal"), "utf8"), "02-bom-utf8.cal");
assertEq(k02.ok, true, "k02 UTF-8 BOM-os fájl elfogadva");
assertApprox(k02.sensitivity, -0.7423, 0.0005, "k02 BOM utáni Sens Factor kinyerve");
assertEq(k02.points.length, 3, "k02 3 pont");

const k03 = parseMicCalibration(fs.readFileSync(path.join(CAL_DIR, "03-pontosvesszo-tizedesvesszo.csv"), "utf8"), "03-pontosvesszo-tizedesvesszo.csv");
assertEq(k03.ok, true, "k03 pontosvessző + tizedesvessző");
assertApprox(k03.points[0].db, 0.8, 0.001, "k03 20 Hz +0,8 dB");

const k04 = parseMicCalibration(fs.readFileSync(path.join(CAL_DIR, "04-tabulator-3oszlop.frd"), "utf8"), "04-tabulator-3oszlop.frd");
assertEq(k04.ok, true, "k04 tabulátor 3 oszlop");
assertEq(k04.points.length, 4, "k04 4 pont");
assertApprox(k04.points[0].phase, 12.5, 0.01, "k04 fázis oszlop");

const k05 = parseMicCalibration(fs.readFileSync(path.join(CAL_DIR, "05-rendezetlen-dupla.txt"), "utf8"), "05-rendezetlen-dupla.txt");
assertEq(k05.ok, true, "k05 rendezetlen és ismétlődő sorok rendezve és összevonva");
assertEq(k05.points.length, 4, "k05 5 sorból 4 egyedi frekvencia (1000 Hz összevonva)");
assertApprox(k05.points[1].freq, 500.0, 0.01, "k05 rendezve: 500 Hz");
assertApprox(k05.points[2].freq, 1000.0, 0.01, "k05 rendezve: 1000 Hz");
assertApprox(k05.points[2].db, 0.0, 0.01, "k05 1000 Hz átlag (+0.2 és -0.2 -> 0.0)");

const k06 = parseMicCalibration(fs.readFileSync(path.join(CAL_DIR, "06-keves-pont.txt"), "utf8"), "06-keves-pont.txt");
assertEq(k06.ok, false, "k06 túl kevés pont elutasítva");
assertEq(k06.error, "tooFewPoints", "k06 tooFewPoints hibakód");

const k07 = parseMicCalibration(fs.readFileSync(path.join(CAL_DIR, "07-fejlec-szamokkal-0deg.txt"), "utf8"), "07-fejlec-szamokkal-0deg.txt");
assertEq(k07.ok, true, "k07 idézőjel nélküli, számokat tartalmazó fejlécsorok elfogadva");
assertApprox(k07.sensitivity, -0.7423, 0.0005, "k07 idézőjel nélküli Sens Factor kinyerve");
assertEq(k07.calAngle, 0, "k07 0° felismerve a fejlécből");
assertEq(k07.points.length, 4, "k07 4 adatpont");

const k08 = parseMicCalibration(fs.readFileSync(path.join(CAL_DIR, "08-mikrofon-90deg.cal"), "utf8"), "08-mikrofon-90deg.cal");
assertEq(k08.ok, true, "k08 90°-os fájlnév");
assertEq(k08.calAngle, 90, "k08 fájlnévből 90° felismerve");

const k09 = parseMicCalibration(fs.readFileSync(path.join(CAL_DIR, "09-mikrofon-0deg.cal"), "utf8"), "09-mikrofon-0deg.cal");
assertEq(k09.ok, true, "k09 0°-os fájlnév");
assertEq(k09.calAngle, 0, "k09 fájlnévből 0° felismerve");

// 21. Szigorú J2 / M3 / M4 / M5 ellenőrzések (csatornánkénti sávok, késleltetés, hiányzó konvolúció)
console.log("Teszt 21: Szigorú csatorna-, késleltetés- és kihagyás-ellenőrzések");
// 02-szoba-bal-jobb: minden sáv pontosan a saját oldalán, és a jobb oldaliak nem keverednek a balra (M3, M4)
const expL02 = [[42, -7.5, 6.0], [87, -4.0, 3.5], [210, 2.5, 2.0], [8000, -1.5, 0.71]];
const expR02 = [[45, -6.0, 5.5], [160, -3.5, 4.0], [8000, -1.5, 0.71]];
expL02.forEach(([f, g, q], i) => {
  assertApprox(p2.bandsL[i].freq, f, 0.05, `02 L[${i}] freq`);
  assertApprox(p2.bandsL[i].gain, g, 0.05, `02 L[${i}] gain`);
  assertApprox(p2.bandsL[i].q, q, 0.02, `02 L[${i}] Q`);
});
expR02.forEach(([f, g, q], i) => {
  assertApprox(p2.bandsR[i].freq, f, 0.05, `02 R[${i}] freq`);
  assertApprox(p2.bandsR[i].gain, g, 0.05, `02 R[${i}] gain`);
  assertApprox(p2.bandsR[i].q, q, 0.02, `02 R[${i}] Q`);
});
assertEq(p2.bandsL.some(b => Math.abs(b.freq - 45) < 0.5 || Math.abs(b.freq - 160) < 0.5), false, "02 L nem tartalmazza R sávjait");
assertEq(p2.bandsR.some(b => Math.abs(b.freq - 42) < 0.5 || Math.abs(b.freq - 87) < 0.5), false, "02 R nem tartalmazza L sávjait");
// Delay ms egységben marad (0.35 ms, nem 0.35/48 mintában: M5)
assertEq(p2.delayLMs > 0.30 && p2.delayLMs < 0.40, true, "02 Delay: 0.35 ms pontosan ms-ban értelmezve (M5)");
// 07-konvolucio: tetszőleges nem létező fájl is elutasítva, nem csak beégetett név
const p7Arbitrary = parseApoText("Convolution: tetszoleges-nem-letezo-999.wav\n", { checkFileExists: () => false });
assertEq(p7Arbitrary.convL, "", "07 nem létező WAV nem töltődik be");
assertEq(p7Arbitrary.skipped.length >= 1, true, "07 nem létező WAV a kihagyottak közé kerül");
// 11-camilladsp: a pipeline-ban nem hivatkozott DiffEq megnevezve marad ki, a láncon kívüli Conv nem kerül a kimenetbe
assertEq(p11.skipped.filter(s => s[1].includes("DiffEq")).length, 1, "11 DiffEq nem támogatott -> megnevezve kimaradt");

console.log(`\n========================================`);
console.log(`MINDEN TESZT SIKERES: ${passed} / ${total} ellenőrzés rendben!`);
console.log(`========================================\n`);
