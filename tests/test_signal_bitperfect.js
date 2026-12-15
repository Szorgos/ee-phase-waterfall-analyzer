/**
 * Egységteszt a régi (4.x) felület „Bitpontos” jelvényének feltételére (sigConversion, sigIsBitperfect).
 * A tényleges gui_integrated_system.html kódot tölti be vm-ben.
 * Futtatás: node tests/test_signal_bitperfect.js
 */

const fs = require('fs');
const path = require('path');
const vm = require('vm');
const assert = require('assert');

const html = fs.readFileSync(path.join(__dirname, '..', 'gui_integrated_system.html'), 'utf8');

const mConv = html.match(/function sigConversion\(st, fmt\) \{[\s\S]*?\n\}/);
const mBit = html.match(/function sigIsBitperfect\(st\) \{[\s\S]*?\n\}/);
assert(mConv, 'sigConversion nem található a gui_integrated_system.html-ben');
assert(mBit, 'sigIsBitperfect nem található a gui_integrated_system.html-ben');

// A „most szól” állapotot a felületen az aqNowPlaying adja; itt a teszt állítja be a forrásformátumot
const ctx = { aqNowPlaying: null };
vm.runInNewContext(`${mConv[0]}\n${mBit[0]}\nthis.sigConversion = sigConversion;\nthis.sigIsBitperfect = sigIsBitperfect;`, ctx);
const { sigConversion, sigIsBitperfect } = ctx;
const playing = fmt => { ctx.aqNowPlaying = { getSnapshot: () => ({ media: { available: true, fmt } }) }; };

const PCM96 = { bits: 24, rate: 96000, dsd: 0 };
const PCM44 = { bits: 16, rate: 44100, dsd: 0 };
const DSD64 = { bits: 0, rate: 2822400, dsd: 2822400 };
const untouched = {
  path: { transparent: true, playerRate: 96000, dop: { want: false, active: false } },
  upsample: { active: false, srcRate: 96000, targetRate: 96000, actualDacRate: 96000, resampleWarning: false, reason: 'off' },
};

// 1. Érintetlen lánc, azonos ráta: nincs átalakítás, bitpontos
assert.strictEqual(sigConversion(untouched, PCM96), '');
playing(PCM96);
assert.strictEqual(sigIsBitperfect(untouched), true, 'érintetlen lánc, azonos ráta: bitpontos');

// 2. DSD → PCM (a lelet esete: a lánc érintetlen, a kimenet 48 kHz)
const dsdPcm = {
  path: { transparent: true, playerRate: 352800, dop: { want: false, active: false } },
  upsample: { active: false, reason: 'dsd', actualDacRate: 48000 },
};
assert.strictEqual(sigConversion(dsdPcm, DSD64), 'dsd');
playing(DSD64);
assert.strictEqual(sigIsBitperfect(dsdPcm), false, 'DSD → PCM: nem bitpontos');

// 2b. DoP / natív DSD: a DSD-adat változatlanul megy ki
const dop = { path: { transparent: true, playerRate: 176400, dop: { want: true, active: true, native: false } } };
assert.strictEqual(sigConversion(dop, DSD64), '');
assert.strictEqual(sigIsBitperfect(dop), true, 'DoP mellett marad a bitpontos');

// 3. Felmintavételezés a lejátszóban (44,1 → 88,2 kHz)
const ups = {
  path: { transparent: true, playerRate: 88200 },
  upsample: { active: true, srcRate: 44100, targetRate: 88200, actualDacRate: 88200, reason: '' },
};
assert.strictEqual(sigConversion(ups, PCM44), 'upsample');
playing(PCM44);
assert.strictEqual(sigIsBitperfect(ups), false, 'felmintavételezés: nem bitpontos');

// 4. Rendszerhang felmintavételezése, ha a lejátszó nem szól; az 1:1 átengedés nem átalakítás
const live = (converter, playerRate) => ({
  path: { transparent: true, playerRate },
  liveUpsample: { active: true, ownEngine: true, srcRate: 44100, targetRate: 88200, converter },
});
ctx.aqNowPlaying = { getSnapshot: () => ({ media: null }) };
assert.strictEqual(sigConversion(live('fftdd', 0), null), 'upsample');
assert.strictEqual(sigIsBitperfect(live('fftdd', 0)), false, 'rendszerhang-felmintavételezés: nem bitpontos');
assert.strictEqual(sigConversion(live('none', 0), null), '', '1:1 átengedés nem átalakítás');
assert.strictEqual(sigIsBitperfect(live('none', 0)), true);
assert.strictEqual(sigConversion({ path: { playerRate: 0 }, liveUpsample: { active: true, ownEngine: false } }, null), 'upsample',
  'a PipeWire átalakítója is átalakítás');
// ha a lejátszó szól, a rendszerhang állapota nem számít
assert.strictEqual(sigConversion(live('fftdd', 96000), PCM96), '');

// 5. Rátaváltás: a motor jelzése, a fájl és a lejátszó rátája, a lejátszó és a DAC rátája
assert.strictEqual(sigConversion({ path: { playerRate: 96000 }, upsample: { resampleWarning: true } }, PCM96), 'resample');
assert.strictEqual(sigConversion({ path: { playerRate: 48000 }, upsample: { active: false } }, PCM44), 'resample');
const dacOther = { path: { transparent: true, playerRate: 44100 }, upsample: { active: false, actualDacRate: 48000 } };
assert.strictEqual(sigConversion(dacOther, PCM44), 'resample');
playing(PCM44);
assert.strictEqual(sigIsBitperfect(dacOther), false, 'a DAC más rátán fut: nem bitpontos');

// 6. A motor jelzése nélkül soha nem bitpontos; hiányzó mező nem jelent átalakítást
playing(PCM96);
assert.strictEqual(sigIsBitperfect({ path: { transparent: false, playerRate: 96000 } }), false);
assert.strictEqual(sigIsBitperfect({ path: { playerRate: 96000 } }), false, 'hiányzó transparent: nem bitpontos');
assert.strictEqual(sigIsBitperfect({}), false);
assert.strictEqual(sigIsBitperfect(null), false);
assert.strictEqual(sigConversion(null, null), '');
assert.strictEqual(sigConversion({ path: { transparent: true } }, null), '');
// Windows, nem kizárólagos mód: az actualDacRate 0, ebből nem következik átalakítás
assert.strictEqual(sigConversion({ path: { playerRate: 44100 }, upsample: { active: false, actualDacRate: 0 } }, PCM44), '');
// a „most szól” modul nélkül (még nem állt fel) a függvény nem dob hibát
ctx.aqNowPlaying = null;
assert.strictEqual(sigIsBitperfect(untouched), true);

// 7. A négy jelvényhely a közös függvényt hívja; a path.transparent-ből közvetlenül nem lesz „Bitpontos”
assert.strictEqual((html.match(/sigIsBitperfect\(/g) || []).length, 4, 'egy meghatározás és három hívás (a jelút-sor két ága közös)');
assert(/const bitperfect = sigIsBitperfect\(engineStatus\);/.test(html), 'aoRenderPath a közös függvényt hívja');
assert(/const isMotorBitperfect = !!\(p && !p\.mixer && sigIsBitperfect\(st\)\);/.test(html), 'a Most szól jelút-sáv a közös függvényt hívja');
assert(/const isBitperfect = !!\(p && !p\.mixer && sigIsBitperfect\(st\)\);/.test(html), 'az oldalsáv jelút-kártyája a közös függvényt hívja');
const bitperfectLines = html.split(/\r?\n/).filter(l => /t\("(ao|sig)\.bitperfect"\)/.test(l));
assert.strictEqual(bitperfectLines.length, 4, 'négy hely írja ki a „Bitpontos” feliratot');
for (const l of bitperfectLines) assert(!/p\.transparent/.test(l), 'a felirat nem a path.transparent-ből jön közvetlenül: ' + l.trim());

console.log('test_signal_bitperfect: OK');
