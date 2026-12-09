#!/usr/bin/env node
/**
 * EQ-import meredekségének élő tesztje: a valódi import_parser.js kimenete a futó motorba megy (set_eq), és a motor
 * saját válaszából (get_eq_response, LSP-szűrők) mérjük a meredekséget. Így az import és a motor együtt ellenőrzött:
 * a „HP 24 dB” tényleg 24 dB/okt-val vág (korábban APO módban 12-vel), a 18 dB-es sor megnevezve kimarad.
 * Indítás: tests/live/multiout_live.sh <build> node tests/live/eq_import_slope_live.js   (Node 22+: beépített WebSocket)
 * Önállóan: AQ_PORT=<port> node tests/live/eq_import_slope_live.js
 */
"use strict";
const path = require("path");
const { parseApoText } = require(path.join(__dirname, "..", "..", "import_parser.js"));

const PORT = parseInt(process.env.AQ_PORT || process.argv[2] || "47810", 10);
let fails = 0;
function check(ok, text) {
  console.log((ok ? "  [OK]   " : "  [HIBA] ") + text);
  if (!ok) fails++;
}

function connect() {
  return new Promise((resolve, reject) => {
    const ws = new WebSocket(`ws://127.0.0.1:${PORT}/`);
    const waiters = [];
    ws.onmessage = (ev) => {
      if (typeof ev.data !== "string") return;
      let m;
      try { m = JSON.parse(ev.data); } catch { return; }
      for (let i = 0; i < waiters.length; i++) {
        if (waiters[i].pred(m)) { waiters.splice(i, 1)[0].resolve(m); break; }
      }
    };
    ws.onerror = () => reject(new Error(`nem érhető el a motor a ${PORT}-es porton`));
    ws.onopen = () => resolve({
      send: (o) => ws.send(JSON.stringify(o)),
      wait: (pred, ms = 5000) => new Promise((res, rej) => {
        const w = { pred, resolve: (m) => { clearTimeout(t); res(m); } };
        const t = setTimeout(() => { waiters.splice(waiters.indexOf(w), 1); rej(new Error("időtúllépés")); }, ms);
        waiters.push(w);
      }),
      close: () => ws.close(),
    });
  });
}

/** A motor görbéje egy frekvencián (log-frekvencia szerinti interpoláció). */
function magAt(resp, f) {
  const fr = resp.freq, mg = resp.mag;
  let i = 0;
  while (i < fr.length - 2 && fr[i + 1] < f) i++;
  const t = (Math.log(f) - Math.log(fr[i])) / (Math.log(fr[i + 1]) - Math.log(fr[i]));
  return mg[i] + t * (mg[i + 1] - mg[i]);
}

(async () => {
  const c = await connect();
  c.send({ type: "hello", client: "eq_import_slope_live" });
  const st = await c.wait((m) => m.type === "state");
  check(!!st && st.caps !== undefined, `a motor válaszol a ${PORT}-es porton (state.caps megjött)`);

  const cases = [
    { line: "Filter 1: ON HP 24 dB Fc 100 Hz", f1: 25, f2: 12.5, want: 24 },
    // Az aluláteresztőt a Nyquisttől távol mérjük (a bilineáris transzformáció ott meredekít)
    { line: "Filter 1: ON LP 24 dB Fc 200 Hz", f1: 800, f2: 1600, want: 24 },
    { line: "Filter 1: ON HP 48 dB Fc 100 Hz", f1: 50, f2: 25, want: 48 },
    { line: "Filter 1: ON HP 12 dB Fc 100 Hz", f1: 25, f2: 12.5, want: 12 },
  ];
  let seq = 1000;
  for (const cs of cases) {
    const p = parseApoText(cs.line);
    if (p.bandsL.length !== 1) { check(false, `${cs.line}: az import nem adott sávot`); continue; }
    const b = p.bandsL[0];
    const band = { type: b.type, mode: b.mode, slope: b.slope, freq: b.freq, gain: b.gain, q: b.q, width: b.width };
    c.send({ type: "set_eq", bands: [band], preamp: 0, split: 0, seq: ++seq });
    c.send({ type: "get_eq_response", seq: ++seq });
    const want = seq;
    const r = await c.wait((m) => m.type === "eq_response" && m.seq === want);
    const motor = Math.abs(magAt(r, cs.f2) - magAt(r, cs.f1));
    const preview = Math.abs(b.evalGainDb(cs.f2) - b.evalGainDb(cs.f1));
    check(Math.abs(motor - cs.want) <= 0.5 && Math.abs(preview - motor) <= 0.5,
      `${cs.line}: mode ${b.mode}, slope ${b.slope}, q ${b.q} → a motor ${motor.toFixed(1)} dB/okt ` +
      `(várt ${cs.want}), a parser görbéje ${preview.toFixed(1)} dB/okt`);
  }

  const p18 = parseApoText("Filter 1: ON HP 18 dB Fc 100 Hz");
  check(p18.bandsL.length === 0 && p18.skipped.length === 1 && p18.skipped[0][2] === "passSlope",
    `HP 18 dB: kimarad, ok: „${p18.skipped[0] && p18.skipped[0][1]}”`);

  // Visszaállítás: üres EQ
  c.send({ type: "set_eq", bands: [], preamp: 0, split: 0 });
  c.close();
  console.log(fails ? `\n${fails} HIBA` : "\nMINDEN ELLENŐRZÉS RENDBEN");
  process.exit(fails ? 1 : 0);
})().catch((e) => { console.log("  [HIBA] " + e.message); process.exit(1); });
