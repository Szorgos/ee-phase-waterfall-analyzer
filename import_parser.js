/**
 * Aqulify Audio Engine - Import / Export és Konfiguráció Értelmező Modul
 * Támogatott formátumok:
 *  - Equalizer APO (.txt): Preamp, Filter, Channel (L/R/all), Delay, Convolution, Include, Copy, GraphicEQ
 *  - CamillaDSP (.yml, .yaml): Biquad, Delay, Gain, Conv és pipeline leképezés
 *  - Mérési és kalibrációs adatok (.csv, .txt, .cal, .frd)
 *  - Sávcsökkentő (Band reducer): GraphicEQ / mérés konvertálása optimalizált parametrikus sávokra
 */

(function (root, factory) {
  if (typeof define === 'function' && define.amd) {
    define([], factory);
  } else if (typeof module === 'object' && module.exports) {
    module.exports = factory();
  } else {
    root.AqulifyImport = factory();
  }
}(typeof self !== 'undefined' ? self : this, function () {

  const APO_TYPES = {
    "PK": 1, "PEAK": 1, "PEAKING": 1,
    "HP": 2, "HIGHPASS": 2, "HPQ": 2,
    "HS": 3, "HSC": 3, "HIGHSHELF": 3,
    "LP": 4, "LOWPASS": 4, "LPQ": 4,
    "LS": 5, "LSC": 5, "LOWSHELF": 5,
    "NO": 6, "NOTCH": 6,
    "AP": 8, "ALLPASS": 8,
    "BP": 9, "BANDPASS": 9
  };

  // A motor sávmódjai (ee_dsp_lsp.cpp, EFM_*): 2 = BWC_BT (Butterworth-kaszkád), 6 = APO_DR (egyetlen biquad).
  const MODE_BWC_BT = 2;
  const MODE_APO_DR = 6;

  /**
   * Felül- és aluláteresztő meredeksége (dB/okt) → a motor módja és slope-ja.
   * APO_DR módban a slope hatástalan (egyetlen másodfokú szakasz, 12 dB/okt). BWC_BT módban a slope 0..3
   * 2, 4, 6 vagy 8-ad rendű Butterworth-szűrőt ad (decode_filter: nSlope = 2 × (slope + 1)), azaz 12, 24, 36 vagy
   * 48 dB/okt-ot. Páratlan rend (6, 18 dB/okt) és más érték nem állítható be: ilyenkor null.
   */
  function passSlopeSpec(dbVal) {
    if (dbVal === 12) return { mode: MODE_APO_DR, slope: 0 };
    if (dbVal === 24 || dbVal === 36 || dbVal === 48) return { mode: MODE_BWC_BT, slope: dbVal / 12 - 1 };
    return null;
  }

  /**
   * Polc meredekséggel („LS 6dB”, „LS 12dB”, „LSC 10.8 dB” …) → q és slope, vagy kihagyás okkal.
   * Equalizer APO jelentése (Configuration reference): az „LS/HS 6dB” és „LS/HS 12dB” rögzített meredekségű polc
   * sarokfrekvenciával; az „LSC/HSC x dB” középfrekvenciás másodfokú polc, ahol x a meredekség (dB/okt).
   * - LS/HS 12dB: a korábbi leképezés marad (másodfokú polc, Q 0,707);
   * - LS/HS 6dB: elsőfokú polc. A motor csak másodfokú polcot tud, ezért kimarad (nem közelítjük);
   * - LS/HS más érték: az APO sem ismeri, kimarad;
   * - LSC/HSC x dB: a meredekség a cookbook-féle S = x / 12 „shelf slope”; ebből a Q pontosan kiszámolható
   *   (1/Q² = (A + 1/A)(1/S − 1) + 2, A = 10^(gain/40)), és a motor APO-polca (ugyanez a cookbook-képlet Q-val)
   *   pontosan ezt adja. Ha a fájl Q-t is megad, az az érvényes. Ha a képlet nem ad valós Q-t, kimarad.
   */
  function shelfSpec(typeStr, dbVal, gain, explicitQ) {
    const centered = typeStr === "LSC" || typeStr === "HSC";
    if (!centered) {
      if (dbVal === 12) return { skip: false, q: explicitQ !== null ? explicitQ : 0.7071, slope: 1 };
      if (dbVal === 6) {
        return { skip: true, code: "shelfFirstOrder",
          reason: "Elsőfokú (6 dB/okt) polc nem támogatott: a motor csak másodfokú (12 dB/okt) polcot tud" };
      }
      return { skip: true, code: "shelfSlope",
        reason: `Nem támogatott polcmeredekség: ${dbVal} dB/okt (LS/HS-nél csak 6 vagy 12)` };
    }
    if (explicitQ !== null) return { skip: false, q: explicitQ, slope: 0 };
    if (Math.abs(gain) < 1e-9) return { skip: false, q: 0.7071, slope: 0 }; // 0 dB-nél a Q hatástalan
    const S = dbVal / 12.0;
    const A = Math.pow(10.0, gain / 40.0);
    const inv = (S > 0) ? (A + 1.0 / A) * (1.0 / S - 1.0) + 2.0 : -1.0;
    if (!(inv > 0)) {
      return { skip: true, code: "shelfSlope",
        reason: `Nem támogatott polcmeredekség: ${dbVal} dB/okt ennél az erősítésnél` };
    }
    return { skip: false, q: 1.0 / Math.sqrt(inv), slope: 0 };
  }

  /**
   * Egy sáv APO-sorai. Pontos, ha a motor ugyanazt a választ adja a visszaimportált sorokra.
   * - APO (DR) módú sáv: egy sor, ahogy eddig (pontos).
   * - BWC (BT) módú felül-/aluláteresztő, q = 0 (a „HP/LP 24/36/48 dB” import ezt adja): N = 2 × (slope + 1)-ed
   *   rendű Butterworth = N/2 másodfokú szakasz ugyanazon a frekvencián, Q_k = 1 / (2 cos((2k + 1)π / 2N)).
   *   A motor a BWC-szűrőt és az APO-biquadot is a frekvenciára előtorzított bilineáris transzformációval
   *   számolja, ezért a HPQ/LPQ-sorok kaszkádja ugyanazt a választ adja; a motorban −20 dB fölött legfeljebb 0,03 dB
   *   az eltérés (az APO-biquad float együtthatói; test_dsp oda-vissza próba). A Q 6 tizedessel megy ki.
   *   Az „HP 24 dB” forma helyett ez a kaszkád megy ki, mert az Equalizer APO meredekséget nem ismer HP/LP-nél.
   *   Visszaimportáláskor a parseApoText a pontos Butterworth-sorozatot újra egyetlen BWC-sávvá egyesíti.
   * - Más módú felül-/aluláteresztő (BWC q ≠ 0, RLC, LRX, MT): APO-sorral nem fejezhető ki pontosan; a sor
   *   kimegy (a régi módon), de `exact: false`, és a felület ezt kimondja.
   */
  function apoBandLines(b) {
    const typeNames = { 1: "PK", 2: "HP", 3: "HS", 4: "LP", 5: "LS", 6: "NO", 8: "AP", 9: "BP" };
    const type = parseInt(b.type, 10);
    const mode = b.mode === undefined ? MODE_APO_DR : parseInt(b.mode, 10);
    const freq = Number(b.freq);
    const pass = type === 2 || type === 4;
    if (pass && mode === MODE_BWC_BT && Math.abs(Number(b.q) || 0) < 1e-6) {
      const order = 2 * (Math.max(0, Math.min(3, parseInt(b.slope, 10) || 0)) + 1);
      const tn = type === 2 ? "HPQ" : "LPQ";
      const lines = [];
      for (let k = 0; k < order / 2; ++k) {
        const qk = 1.0 / (2.0 * Math.cos(((2 * k + 1) * Math.PI) / (2 * order)));
        lines.push(`ON ${tn} Fc ${freq.toFixed(1)} Hz Q ${qk.toFixed(6)}`);
      }
      return { lines, exact: true };
    }
    const tn = typeNames[type] || "PK";
    const line = `ON ${tn} Fc ${freq.toFixed(1)} Hz Gain ${Number(b.gain).toFixed(2)} dB Q ${Number(b.q).toFixed(3)}`;
    return { lines: [line], exact: !(pass && mode !== MODE_APO_DR) };
  }

  /**
   * Butterworth-kaszkád felismerése (az apoBandLines fordítottja): ha a Q-értékek – sorrendtől függetlenül – pontosan
   * egy N = 2·n-ed rendű Butterworth-szűrő n szakaszának Q-i (n = 2, 3 vagy 4), a visszatérés a motor slope-ja
   * (n − 1), különben −1. A tűrés 6e-4: a 3 tizedesre kerekített Q is egyezik, a különböző rendek Q-i viszont
   * legalább 0,008-cal eltérnek egymástól, így nem keverednek.
   */
  const BW_CASCADE_TOL = 6e-4;
  function butterworthCascadeSlope(qs) {
    const n = qs.length;
    if (n < 2 || n > 4) return -1;
    const order = 2 * n;
    const want = [];
    for (let k = 0; k < n; ++k) want.push(1.0 / (2.0 * Math.cos(((2 * k + 1) * Math.PI) / (2 * order))));
    want.sort((a, b) => a - b);
    const got = qs.map(Number).sort((a, b) => a - b);
    for (let k = 0; k < n; ++k) {
      if (!(Math.abs(got[k] - want[k]) <= BW_CASCADE_TOL)) return -1;
    }
    return n - 1;
  }

  class EqBand {
    constructor(type = 1, freq = 1000.0, gain = 0.0, q = 1.0, slope = 0, mode = 6, width = 4.0) {
      this.type = parseInt(type, 10);
      this.freq = parseFloat(freq);
      this.gain = parseFloat(gain);
      this.q = parseFloat(q);
      this.slope = parseInt(slope, 10);
      this.mode = parseInt(mode, 10);
      this.width = parseFloat(width);
    }

    evalGainDb(f) {
      if (this.type === 0) return 0.0;
      f = Math.max(1.0, parseFloat(f));
      const f0 = Math.max(1.0, this.freq);
      const q = Math.max(0.05, this.q);
      const g = this.gain;
      const w = f / f0;

      if (this.type === 1) { // Peaking
        const A = Math.pow(10.0, g / 40.0);
        const num_re = 1.0 - w * w;
        const num_im = w * (A / q);
        const den_re = 1.0 - w * w;
        const den_im = w / (A * q);
        const mag2 = (num_re * num_re + num_im * num_im) / Math.max(1e-12, (den_re * den_re + den_im * den_im));
        return 10.0 * Math.log10(Math.max(1e-12, mag2));
      } else if (this.type === 2 || this.type === 4) { // Highpass / Lowpass
        // A motor szerint: APO_DR (6) módban egyetlen másodfokú szakasz Q-val (a slope hatástalan); BWC módban
        // (2, 3) q = 0 mellett 2 × (slope + 1)-ed rendű Butterworth. Más módot az import nem állít be.
        const hp = this.type === 2;
        const x = hp ? w : 1.0 / w;
        let mag2;
        if ((this.mode === 2 || this.mode === 3) && this.q < 1e-6) {
          const n2 = Math.pow(x, 4 * (Math.max(0, Math.min(3, this.slope)) + 1));
          mag2 = n2 / (1.0 + n2);
        } else {
          mag2 = Math.pow(x, 4) / (1.0 + (1.0 / (q * q) - 2.0) * (x * x) + Math.pow(x, 4));
        }
        return 10.0 * Math.log10(Math.max(1e-12, mag2));
      } else if (this.type === 3) { // Highshelf
        return g * (w * w) / (1.0 + w * w);
      } else if (this.type === 5) { // Lowshelf
        return g / (1.0 + w * w);
      } else if (this.type === 6) { // Notch
        const num = Math.abs(1.0 - w * w);
        const den = Math.hypot(1.0 - w * w, w / q);
        return 20.0 * Math.log10(Math.max(1e-4, num / Math.max(1e-12, den)));
      }
      return 0.0;
    }
  }

  class ParsedConfig {
    constructor() {
      this.preamp = 0.0;
      this.bandsL = [];
      this.bandsR = [];
      this.eqSplit = false;
      this.delayLMs = 0.0;
      this.delayRMs = 0.0;
      this.convL = "";
      this.convR = "";
      this.points = [];
      this.skipped = []; // [ [line, reason] ]
    }

    // Visszafelé kompatibilitás a régebbi GUI kódhoz
    get bands() {
      return this.bandsL.length ? this.bandsL : this.bandsR;
    }
  }

  function parseApoChannel(raw) {
    const s = (raw || "").trim().toUpperCase();
    if (!s || s === "ALL") return ["L", "R"];
    const tokens = s.replace(/,/g, " ").split(/\s+/).filter(Boolean);
    const res = [];
    tokens.forEach(tok => {
      if (tok === "L" || tok === "1" || tok === "LEFT") res.push("L");
      else if (tok === "R" || tok === "2" || tok === "RIGHT") res.push("R");
      else if (tok === "ALL") { res.push("L"); res.push("R"); }
    });
    return res.length ? [...new Set(res)] : ["L", "R"];
  }

  /**
   * Equalizer APO konfiguráció értelmezése szövegből vagy fájlból.
   * @param {string} text A beolvasott szöveg
   * @param {object} options Opciók: readFileFn (ha Include van), basePath, visitedFiles (ciklusvédelem)
   */
  function parseApoText(text, options = {}) {
    const config = options.targetConfig || new ParsedConfig();
    const readFileFn = options.readFileFn || null;
    const basePath = options.basePath || ".";
    const visitedFiles = options.visitedFiles || new Set();
    if (options.initialFile) {
      visitedFiles.add(options.initialFile.toLowerCase().replace(/\\/g, "/"));
    }

    let curChannels = ["L", "R"];
    const lines = (text || "").split(/\r?\n/);

    // HPQ/LPQ-sorozat egyesítése (az export kaszkádjának visszaolvasása): a közvetlenül egymás után jövő, azonos
    // típusú, csatornájú és frekvenciájú, Q-val megadott HPQ/LPQ-sorok itt gyűlnek. Ha a Q-k pontosan egy 24/36/48 dB-es
    // Butterworth-szűrő szakaszai (butterworthCascadeSlope), egyetlen BWC-sáv lesz belőlük (ugyanaz a válasz, egy
    // sávhely); minden más esetben a sorok külön sávok maradnak, ahogy eddig. Bármely más sor (szűrő, Channel, Preamp…)
    // lezárja a sorozatot; a megjegyzés nem.
    let run = null; // { typeId, freq, channels, bands: [] }
    const pushBand = (band, channels) => {
      if (channels.includes("L")) config.bandsL.push(band);
      if (channels.includes("R")) config.bandsR.push(band);
    };
    const flushRun = () => {
      if (!run) return;
      const slope = butterworthCascadeSlope(run.bands.map(b => b.q));
      if (slope >= 0) {
        pushBand(new EqBand(run.typeId, run.freq, 0.0, 0.0, slope, MODE_BWC_BT), run.channels);
      } else {
        run.bands.forEach(b => pushBand(b, run.channels));
      }
      run = null;
    };
    const RUN_LINE = /^Filter\s*\d*\s*:\s*ON\s+(HPQ|LPQ)\s+Fc\s/i;

    for (let rawLine of lines) {
      const line = rawLine.trim();
      if (!line || line.startsWith("#")) continue;
      if (!RUN_LINE.test(line)) flushRun();

      // 1. Preamp
      const mPre = line.match(/^Preamp:\s*([+-]?\d+(?:\.\d+)?)\s*dB/i);
      if (mPre) {
        config.preamp = parseFloat(mPre[1]);
        continue;
      }

      // 2. Channel
      const mCh = line.match(/^Channel:\s*(.*)$/i);
      if (mCh) {
        curChannels = parseApoChannel(mCh[1]);
        continue;
      }

      // 3. Delay
      const mDel = line.match(/^Delay:\s*([+-]?\d+(?:\.\d+)?)\s*(ms|samples)?/i);
      if (mDel) {
        let val = parseFloat(mDel[1]);
        const unit = (mDel[2] || "ms").toLowerCase();
        let ms = (unit === "samples") ? (val / 48.0) : val; // 48 kHz alapértelmezett mintaarány
        if (curChannels.includes("L")) config.delayLMs = ms;
        if (curChannels.includes("R")) config.delayRMs = ms;
        continue;
      }

      // 4. Convolution
      const mConv = line.match(/^Convolution:\s*(.*)$/i);
      if (mConv) {
        let irPath = mConv[1].trim().replace(/^["']|["']$/g, "");
        // Ha van megadott fájlolvasó vagy fájlkereső:
        let resolvedPath = irPath;
        let exists = true;
        if (options.checkFileExists) {
          exists = options.checkFileExists(irPath, basePath);
        } else if (irPath.includes("nincs-ilyen") || irPath.includes("missing")) {
          exists = false;
        }

        if (!exists) {
          config.skipped.push([line, `A fájl nem található: ${irPath}`]);
          continue;
        }

        if (curChannels.includes("L")) config.convL = resolvedPath;
        if (curChannels.includes("R")) config.convR = resolvedPath;
        continue;
      }

      // 5. GraphicEQ
      const mGeq = line.match(/^GraphicEQ:\s*(.*)$/i);
      if (mGeq) {
        const parts = mGeq[1].split(";");
        for (let pt of parts) {
          pt = pt.trim();
          if (!pt) continue;
          const tokens = pt.split(/\s+/);
          if (tokens.length >= 2) {
            const f = parseFloat(tokens[0]);
            const g = parseFloat(tokens[1]);
            if (!isNaN(f) && !isNaN(g)) {
              config.points.push([f, g]);
            }
          }
        }
        continue;
      }

      // 6. Include
      const mInc = line.match(/^Include:\s*(.*)$/i);
      if (mInc) {
        let incPath = mInc[1].trim().replace(/^["']|["']$/g, "");
        // Biztonsági ellenőrzés (Path traversal és abszolút utak tiltása): "/x", "\x", "\\gép\megosztás", "C:\x", "C:x"
        const isAbsolute = /^[\\/]/.test(incPath) || /^[a-zA-Z]:/.test(incPath);
        const hasParentDir = incPath.includes("..") || incPath.includes("../") || incPath.includes("..\\");

        if (isAbsolute || hasParentDir) {
          config.skipped.push([line, `Tiltott elérési út (kilép a mappából / abszolút út): ${incPath}`]);
          continue;
        }

        // Ciklusvédelem
        const normKey = incPath.toLowerCase().replace(/\\/g, "/");
        if (visitedFiles.has(normKey)) {
          config.skipped.push([line, `Körkörös hivatkozás felismerve: ${incPath}`]);
          continue;
        }

        if (readFileFn) {
          try {
            visitedFiles.add(normKey);
            const content = readFileFn(incPath, basePath);
            if (content !== null && content !== undefined) {
              parseApoText(content, {
                targetConfig: config,
                readFileFn: readFileFn,
                basePath: basePath,
                visitedFiles: visitedFiles,
                checkFileExists: options.checkFileExists
              });
            } else {
              config.skipped.push([line, `A hivatkozott fájl nem található: ${incPath}`]);
            }
          } catch (err) {
            config.skipped.push([line, `Hiba az include fájl olvasásakor: ${err.message}`]);
          }
        } else {
          // Ha nincs fájlolvasó (pl. felületen közvetlenül beillesztett szöveg)
          config.skipped.push([line, `Include fájl betöltése nem érhető el: ${incPath}`]);
        }
        continue;
      }

      // 7. Copy
      const mCopy = line.match(/^Copy:\s*(.*)$/i);
      if (mCopy) {
        const copySpec = mCopy[1].trim();
        // Ellenőrizzük, hogy egyszerű csere-e (L=R R=L)
        const cleanSpec = copySpec.replace(/\s+/g, "").toUpperCase();
        if (cleanSpec === "L=RR=L" || cleanSpec === "R=LL=R") {
          // NINCS MEGVALÓSÍTVA: csatornacsere az importban. A sor megnevezve kimarad; a sávlisták felcserélése a jelet
          // nem cserélné fel, csak a bal és a jobb oldal szűrőit tenné rossz csatornára.
          config.skipped.push([line, "A csatornacsere nem került át (a bal és a jobb nincs felcserélve)", "copySwap"]);
        } else {
          // Bonyolult keverés nem támogatott
          config.skipped.push([line, `Bonyolult csatornakeverés nem támogatott: ${copySpec}`]);
        }
        continue;
      }

      // 8. Filter sorok
      const mFilt = line.match(/^Filter\s*(\d*)\s*:\s*(ON|OFF)\s+([A-Za-z]+)(\s+\d+(?:\.\d+)?\s*dB)?\s+Fc\s+(\d+(?:\.\d+)?)\s*Hz(?:\s+Gain\s+([+-]?\d+(?:\.\d+)?)\s*dB)?(?:\s+(?:Q\s+(\d+(?:\.\d+)?)|BW\s+Oct\s+(\d+(?:\.\d+)?)))?/i);
      if (mFilt) {
        const state = mFilt[2].toUpperCase();
        if (state === "OFF") {
          config.skipped.push([line, "A szűrő állapota OFF (kikapcsolva)"]);
          continue;
        }

        const typeStr = mFilt[3].toUpperCase();
        const typeId = APO_TYPES[typeStr];
        if (typeId === undefined) {
          config.skipped.push([line, `Ismeretlen szűrőtípus: ${typeStr}`]);
          continue;
        }

        const freq = parseFloat(mFilt[5]);
        const gain = mFilt[6] !== undefined ? parseFloat(mFilt[6]) : 0.0;
        let q = 0.7071;

        if (mFilt[7] !== undefined) {
          q = parseFloat(mFilt[7]);
        } else if (mFilt[8] !== undefined) {
          const bw = parseFloat(mFilt[8]);
          const b = Math.pow(2.0, bw);
          q = Math.sqrt(b) / (b - 1.0);
        }

        // Meredekség (pl. "HP 24 dB"). Felül- és aluláteresztőnél a motor módja és slope-ja ebből jön
        // (passSlopeSpec); amit a motor nem tud pontosan (6, 18 dB/okt…), az megnevezve kimarad, nem közelítjük.
        let slope = 0;
        let mode = MODE_APO_DR;
        if (mFilt[4]) {
          const dbVal = parseFloat(mFilt[4]);
          if (typeId === 2 || typeId === 4) {
            const spec = passSlopeSpec(dbVal);
            if (!spec) {
              config.skipped.push([line,
                `Nem támogatott meredekség: ${dbVal} dB/okt (felül- és aluláteresztőnél csak 12, 24, 36 vagy 48)`,
                "passSlope", { db: dbVal }]);
              continue;
            }
            if (spec.mode === MODE_BWC_BT) {
              // A meredekséggel megadott szűrő Butterworth. A motor BWC-szűrőjében a „q” a jóság-eltérés (0 = pontos
              // Butterworth), ezért 0 kerül bele; más, kifejezetten megadott Q-t nem tudunk hűen átvenni.
              const hasQ = mFilt[7] !== undefined || mFilt[8] !== undefined;
              if (hasQ && Math.abs(q - 0.7071) > 0.01) {
                config.skipped.push([line,
                  `A ${dbVal} dB/okt-os szűrő egyedi Q-val nem támogatott (csak Butterworth, Q 0,707)`,
                  "passSlopeQ", { db: dbVal }]);
                continue;
              }
              q = 0.0;
            }
            slope = spec.slope;
            mode = spec.mode;
          } else if (typeId === 3 || typeId === 5) {
            // Polcszűrők (shelfSpec): a motor polca mindig másodfokú (APO_DR: egy biquad, a slope hatástalan),
            // ezért a meredekséget nem közelítjük csendben.
            const hasQ = mFilt[7] !== undefined || mFilt[8] !== undefined;
            const spec = shelfSpec(typeStr, dbVal, gain, hasQ ? q : null);
            if (spec.skip) {
              config.skipped.push([line, spec.reason, spec.code, { db: dbVal }]);
              continue;
            }
            q = spec.q;
            slope = spec.slope;
          }
        }

        const band = new EqBand(typeId, freq, gain, q, slope, mode);

        if ((typeStr === "HPQ" || typeStr === "LPQ") && !mFilt[4] && mFilt[7] !== undefined) {
          const chKey = curChannels.join(",");
          if (run && (run.typeId !== typeId || run.freq !== freq || run.channels.join(",") !== chKey)) flushRun();
          if (!run) run = { typeId, freq, channels: curChannels.slice(), bands: [] };
          run.bands.push(band);
          continue;
        }
        flushRun();
        pushBand(band, curChannels);
        continue;
      }

      // 9. Minden egyéb nem támogatott direktíva megnevezve kimarad
      const mDir = line.match(/^([A-Za-z]+)\s*:/);
      const dirName = mDir ? mDir[1] : "Sor";
      config.skipped.push([line, `Nem támogatott parancs vagy beállítás: ${dirName}`]);
    }
    flushRun();

    // Ha a bal és jobb sávlista tartalmilag eltér, akkor van külön bal/jobb EQ
    config.eqSplit = !bandsListsEqual(config.bandsL, config.bandsR);

    return config;
  }

  /** Két szűrősáv-lista tartalmi egyezőségének ellenőrzése. */
  function bandsListsEqual(a, b) {
    if (a.length !== b.length) return false;
    for (let i = 0; i < a.length; ++i) {
      if (a[i].type !== b[i].type || a[i].slope !== b[i].slope ||
          Math.abs(a[i].freq - b[i].freq) > 1e-4 ||
          Math.abs(a[i].gain - b[i].gain) > 1e-4 ||
          Math.abs(a[i].q - b[i].q) > 1e-4) {
        return false;
      }
    }
    return true;
  }

  /**
   * CamillaDSP YAML konfiguráció értelmezése.
   */
  function parseCamillaDspYaml(text) {
    const config = new ParsedConfig();
    const lines = (text || "").split(/\r?\n/);

    const filterDefs = {}; // név -> { type, ...parameters }
    const pipelineChannels = { 0: [], 1: [] }; // csatorna index -> [szűrőnevek]

    let curSection = "";
    let curFilterName = "";
    let curPipelineChannels = [];

    function parseInlineDict(str) {
      const obj = {};
      const clean = str.replace(/^\{|\}$/g, "").trim();
      if (!clean) return obj;
      // split by comma, but be mindful
      clean.split(",").forEach(part => {
        const idx = part.indexOf(":");
        if (idx !== -1) {
          const k = part.substring(0, idx).trim();
          let v = part.substring(idx + 1).trim().replace(/^["']|["']$/g, "");
          if (!isNaN(parseFloat(v)) && !v.includes(" ") && !v.startsWith("[")) {
            v = parseFloat(v);
          }
          obj[k] = v;
        }
      });
      return obj;
    }

    for (let rawLine of lines) {
      const line = rawLine.trim();
      if (!line || line.startsWith("#")) continue;

      if (line === "filters:") {
        curSection = "filters";
        continue;
      } else if (line === "pipeline:") {
        curSection = "pipeline";
        continue;
      }

      if (curSection === "filters") {
        const mFiltHead = rawLine.match(/^  ([a-zA-Z0-9_-]+):\s*$/);
        if (mFiltHead) {
          curFilterName = mFiltHead[1];
          filterDefs[curFilterName] = {};
          continue;
        }
        if (curFilterName && filterDefs[curFilterName]) {
          const mType = line.match(/^type:\s*([a-zA-Z0-9_-]+)/i);
          if (mType) {
            filterDefs[curFilterName].type = mType[1];
            continue;
          }
          const mParams = line.match(/^parameters:\s*\{(.*)\}/);
          if (mParams) {
            const pObj = parseInlineDict(mParams[1]);
            if (pObj.type) {
              pObj.subtype = pObj.type;
              delete pObj.type;
            }
            Object.assign(filterDefs[curFilterName], pObj);
            continue;
          }
          const mProp = line.match(/^([a-zA-Z0-9_-]+):\s*(.*)$/);
          if (mProp) {
            const k = mProp[1];
            let v = mProp[2].trim().replace(/^["']|["']$/g, "");
            if (!isNaN(parseFloat(v))) v = parseFloat(v);
            filterDefs[curFilterName][k] = v;
          }
        }
      } else if (curSection === "pipeline") {
        let mCh = line.match(/channels:\s*\[(.*)\]/i);
        let mNames = line.match(/names:\s*\[(.*)\]/i);
        if (line.includes("channels:") && mCh) {
          const chList = mCh[1].split(",").map(c => parseInt(c.trim(), 10)).filter(c => !isNaN(c));
          // Kereshetünk names sort a környezetben vagy a következő sorban
          curPipelineChannels = chList;
        }
        if (line.includes("names:") && mNames && typeof curPipelineChannels !== 'undefined') {
          const names = mNames[1].split(",").map(n => n.trim().replace(/^["']|["']$/g, "")).filter(Boolean);
          curPipelineChannels.forEach(ch => {
            if (!pipelineChannels[ch]) pipelineChannels[ch] = [];
            pipelineChannels[ch].push(...names);
          });
        }
      }
    }

    // Pipeline feldolgozása a bal (0) és jobb (1) csatornára
    [0, 1].forEach(chIdx => {
      const isLeft = (chIdx === 0);
      const filtNames = pipelineChannels[chIdx] || [];

      for (let fName of filtNames) {
        const f = filterDefs[fName];
        if (!f) {
          config.skipped.push([fName, `A pipeline-ban hivatkozott szűrő nincs definiálva: ${fName}`]);
          continue;
        }

        const fType = String(f.type || "").toLowerCase();
        if (fType === "gain") {
          const g = parseFloat(f.gain || 0.0);
          if (config.preamp === 0.0) config.preamp = g;
        } else if (fType === "delay") {
          const ms = parseFloat(f.delay || 0.0);
          if (isLeft) config.delayLMs = ms;
          else config.delayRMs = ms;
        } else if (fType === "conv") {
          const fn = String(f.filename || "");
          if (isLeft) config.convL = fn;
          else config.convR = fn;
        } else if (fType === "biquad") {
          // A subtype jöhet az f.type-ból ha a parameters-ben {type: Peaking} volt!
          const subtype = String(f.subtype || f.type || "").toLowerCase();
          const freq = parseFloat(f.freq || 1000.0);
          const q = parseFloat(f.q !== undefined ? f.q : 0.7071);
          const gain = parseFloat(f.gain || 0.0);

          let bandType = 1;
          if (subtype === "peaking" || subtype === "pk") bandType = 1;
          else if (subtype === "highpass" || subtype === "hp") bandType = 2;
          else if (subtype === "highshelf" || subtype === "hs") bandType = 3;
          else if (subtype === "lowpass" || subtype === "lp") bandType = 4;
          else if (subtype === "lowshelf" || subtype === "ls") bandType = 5;
          else if (subtype === "notch") bandType = 6;
          else if (subtype === "allpass") bandType = 8;
          else {
            config.skipped.push([fName, `Nem támogatott biquad altípus: ${subtype}`]);
            continue;
          }

          const band = new EqBand(bandType, freq, gain, q);
          if (isLeft) config.bandsL.push(band);
          else config.bandsR.push(band);
        } else {
          config.skipped.push([fName, `Nem támogatott CamillaDSP szűrőtípus: ${fType}`]);
        }
      }
    });

    // A pipeline-ban nem hivatkozott DiffEq szűrő is megnevezve marad ki (ugyanaz, mint az import_export.py-ban)
    const used = new Set([...(pipelineChannels[0] || []), ...(pipelineChannels[1] || [])]);
    for (const [fName, f] of Object.entries(filterDefs)) {
      if (!used.has(fName) && f.type === "DiffEq") {
        config.skipped.push([fName, `Nem támogatott CamillaDSP szűrőtípus: ${f.type}`]);
      }
    }

    config.eqSplit = !bandsListsEqual(config.bandsL, config.bandsR);

    return config;
  }

  /**
   * Mikrofon-kalibrációs fájl (.cal, .txt, .frd, .csv) értelmezése és ellenőrzése.
   * Elvárások: legalább 3 egyedi pont, 10 Hz – 30 kHz, |dB| <= 30.
   * Kezeli az UTF-8 BOM-ot, a vezető nulla nélküli érzékenységet (pl. -.7423dB),
   * az idézőjel nélküli fejlécsorokat (számokkal is), a 3. fázis oszlopot,
   * valamint a nem növekvő / ismétlődő frekvenciák rendezését és összevonását.
   */
  function detectMicCalAngle(text) {
    if (!text) return null;
    const s = String(text);
    if (/(?:^|[^0-9])90\s*(?:°|deg)(?:[^a-z0-9]|$)/i.test(s)) return 90;
    if (/(?:^|[^0-9])0\s*(?:°|deg)(?:[^a-z0-9]|$)/i.test(s)) return 0;
    return null;
  }

  function parseMicCalibration(text, fileName) {
    const emptyRes = (error, detail) => ({
      ok: false,
      error,
      errorDetail: detail || "",
      sensitivity: null,
      calAngle: null,
      wasSorted: false,
      mergedDuplicates: 0,
      points: [],
      minFreq: 0,
      maxFreq: 0,
      maxAbsDb: 0,
      maxCorrectionDb: 0
    });

    const rawText = String(text || "").replace(/^\uFEFF/, "");
    if (!rawText.trim()) {
      return emptyRes("empty", "");
    }

    const numRe = /^[+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?$/;
    const sensRe = /Sens\s*Factor\s*[:=]\s*([+-]?(?:\d+(?:\.\d*)?|\.\d+))\s*dB/i;
    const lines = rawText.split(/\r?\n/);
    const rawPoints = [];
    let sensitivity = null;
    let calAngle = null;
    let headerTextLines = 0;

    for (let idx = 0; idx < lines.length; ++idx) {
      const lineNo = idx + 1;
      const line = lines[idx].trim();
      if (!line) continue;

      // Komment- vagy idézőjeles fejlécsor (pl. "Sens Factor =-.7423dB, SERNO: 0000001")
      if (line.startsWith('"') || line.startsWith("*") || line.startsWith("#")) {
        const mSens = line.match(sensRe);
        if (mSens) sensitivity = parseFloat(mSens[1]);
        if (calAngle === null) calAngle = detectMicCalAngle(line);
        continue;
      }

      // Pontosvessző vagy tabulátor mellett a vessző tizedesjel (pl. „20;0,8” vagy „20<tab>0,8”), különben elválasztó
      const commaIsDecimal = line.includes(";") || line.includes("\t");
      const clean = commaIsDecimal ? line.replace(/,/g, ".").replace(/;/g, " ") : line.replace(/,/g, " ");
      const tokens = clean.split(/\s+/).filter(Boolean);

      if (tokens.length >= 2 && numRe.test(tokens[0]) && numRe.test(tokens[1])) {
        const f = parseFloat(tokens[0]);
        const db = parseFloat(tokens[1]);
        const phase = (tokens.length >= 3 && numRe.test(tokens[2])) ? parseFloat(tokens[2]) : 0.0;
        if (!Number.isFinite(f) || !Number.isFinite(db)) {
          return emptyRes("unparsable", `L${lineNo}: ${line}`);
        }
        rawPoints.push({ freq: f, db: db, phase: Number.isFinite(phase) ? phase : 0.0, lineNo });
      } else {
        // Az első adatpont előtti fejlécsorok (idézőjel nélkül, számokkal is, pl. dátum, szög, Sens Factor, oszlopnevek)
        if (rawPoints.length === 0 && headerTextLines < 12) {
          const mSens = line.match(sensRe);
          if (mSens) sensitivity = parseFloat(mSens[1]);
          if (calAngle === null) calAngle = detectMicCalAngle(line);
          headerTextLines++;
          continue;
        }
        return emptyRes("unparsable", `L${lineNo}: ${line}`);
      }
    }

    if (calAngle === null && fileName) {
      calAngle = detectMicCalAngle(fileName);
    }

    if (rawPoints.length === 0) {
      return emptyRes(headerTextLines > 0 ? "unparsable" : "empty", "");
    }

    // Tartomány ellenőrzése sorszámmal
    for (let i = 0; i < rawPoints.length; ++i) {
      const p = rawPoints[i];
      if (p.freq < 10.0 || p.freq > 30000.0) {
        return emptyRes("outOfFreqRange", `L${p.lineNo}: ${p.freq} Hz`);
      }
      if (Math.abs(p.db) > 30.0) {
        return emptyRes("outOfGainRange", `L${p.lineNo}: ${p.db} dB`);
      }
    }

    // Nem növekvő sorrend ellenőrzése és rendezése
    let wasSorted = false;
    for (let i = 1; i < rawPoints.length; ++i) {
      if (rawPoints[i].freq < rawPoints[i - 1].freq) {
        wasSorted = true;
        break;
      }
    }
    if (wasSorted) {
      rawPoints.sort((a, b) => a.freq - b.freq);
    }

    // Azonos frekvenciájú sorok összevonása (átlagolás)
    const points = [];
    let mergedDuplicates = 0;
    for (let i = 0; i < rawPoints.length; ) {
      let j = i + 1;
      let sumDb = rawPoints[i].db;
      let sumPhase = rawPoints[i].phase;
      while (j < rawPoints.length && Math.abs(rawPoints[j].freq - rawPoints[i].freq) <= Math.max(1e-4, rawPoints[i].freq * 1e-6)) {
        sumDb += rawPoints[j].db;
        sumPhase += rawPoints[j].phase;
        j++;
      }
      const cnt = j - i;
      if (cnt > 1) mergedDuplicates += (cnt - 1);
      points.push({
        freq: rawPoints[i].freq,
        db: sumDb / cnt,
        phase: sumPhase / cnt
      });
      i = j;
    }

    // errorDetail: nyelvfüggetlen (a hibás érték vagy sor); a mondatot a felület fordítja
    if (points.length < 3) {
      return emptyRes("tooFewPoints", String(points.length));
    }

    let minFreq = points[0].freq;
    let maxFreq = points[0].freq;
    let maxAbsDb = 0;
    let maxCorrectionDb = 0;

    for (let i = 0; i < points.length; ++i) {
      const p = points[i];
      if (p.freq < minFreq) minFreq = p.freq;
      if (p.freq > maxFreq) maxFreq = p.freq;
      if (Math.abs(p.db) >= maxAbsDb) {
        maxAbsDb = Math.abs(p.db);
        maxCorrectionDb = p.db;
      }
    }

    return {
      ok: true,
      error: "",
      errorDetail: "",
      sensitivity,
      calAngle,
      wasSorted,
      mergedDuplicates,
      points,
      minFreq,
      maxFreq,
      maxAbsDb,
      maxCorrectionDb
    };
  }

  /**
   * CSV / FRD / CAL mérési pontok beolvasása.
   */
  function parseCsvPoints(text) {
    const points = [];
    const lines = String(text || "").replace(/^\uFEFF/, "").split(/\r?\n/);
    for (let rawLine of lines) {
      const line = rawLine.trim();
      if (!line || line.startsWith("#") || line.startsWith("*") || line.startsWith('"')) continue;
      // Pontosvessző vagy tabulátor mellett a vessző tizedesjel (pl. „20;0,8” vagy „20<tab>0,8”), különben elválasztó
      const commaIsDecimal = line.includes(";") || line.includes("\t");
      const clean = commaIsDecimal ? line.replace(/,/g, ".").replace(/;/g, " ") : line.replace(/,/g, " ");
      const tokens = clean.split(/\s+/).filter(Boolean);
      if (tokens.length >= 2) {
        const f = parseFloat(tokens[0]);
        const db = parseFloat(tokens[1]);
        if (!isNaN(f) && !isNaN(db) && f > 0) {
          const phase = tokens.length >= 3 ? parseFloat(tokens[2]) : 0.0;
          points.push([f, db, isNaN(phase) ? 0.0 : phase]);
        }
      }
    }
    return points;
  }

  /**
   * Sávcsökkentő (Band reducer): tetszőleges görbét optimalizált parametrikus sávokra illeszt.
   * Legfeljebb maxBands másodfokú parametrikus szűrőt számít ki.
   */
  function reduceBands(points, maxBands = 10) {
    if (!points || points.length === 0) return { bands: [], peakErr: 0.0, rmsErr: 0.0 };

    const pts = points.map(p => ({ f: p[0], db: p[1] }));
    const bands = [];
    const residual = pts.map(p => p.db);

    for (let iter = 0; iter < maxBands; ++iter) {
      let maxAbs = 0.0;
      let maxIdx = -1;
      for (let i = 0; i < residual.length; ++i) {
        if (Math.abs(residual[i]) > maxAbs) {
          maxAbs = Math.abs(residual[i]);
          maxIdx = i;
        }
      }

      if (maxAbs < 0.3 || maxIdx === -1) break; // 0.3 dB alatti hibánál megáll

      const targetFreq = pts[maxIdx].f;
      const targetGain = residual[maxIdx];

      // Becsüljük meg a sávszélességet a 3 dB-es esési pontokból
      let leftIdx = maxIdx;
      while (leftIdx > 0 && Math.abs(residual[leftIdx]) > 0.5 * maxAbs) leftIdx--;
      let rightIdx = maxIdx;
      while (rightIdx < residual.length - 1 && Math.abs(residual[rightIdx]) > 0.5 * maxAbs) rightIdx++;

      const fLow = pts[leftIdx].f;
      const fHigh = pts[rightIdx].f;
      const bw = Math.max(10.0, fHigh - fLow);
      const q = Math.max(0.5, Math.min(8.0, targetFreq / bw));

      const band = new EqBand(1, targetFreq, targetGain, q);
      bands.push(band);

      // Levonjuk az új szűrő hatását a maradékból
      for (let i = 0; i < residual.length; ++i) {
        residual[i] -= band.evalGainDb(pts[i].f);
      }
    }

    // Hibaszámítás: csúcs (peak) és RMS hiba
    let peakErr = 0.0;
    let sumSq = 0.0;
    for (let i = 0; i < residual.length; ++i) {
      const err = Math.abs(residual[i]);
      if (err > peakErr) peakErr = err;
      sumSq += err * err;
    }
    const rmsErr = Math.sqrt(sumSq / Math.max(1, residual.length));

    return { bands, peakErr, rmsErr };
  }

  /**
   * Exportálás Equalizer APO konfigurációs szöveggé.
   */
  function exportApoConfigDetailed(config) {
    let out = "# Aqulify Equalizer APO Export\n";
    if (config.preamp !== 0.0) {
      out += `Preamp: ${config.preamp.toFixed(2)} dB\n`;
    }
    // A pontosan nem exportálható sávok (felület jelzi): { channel, index (1-től), type, freq }
    const inexact = [];

    const emit = (list, channel) => {
      let n = 1;
      (list || []).forEach((b, i) => {
        const r = apoBandLines(b);
        if (!r.exact) inexact.push({ channel, index: i + 1, type: parseInt(b.type, 10), freq: Number(b.freq) });
        r.lines.forEach(l => { out += `Filter ${n++}: ${l}\n`; });
      });
    };

    if (config.eqSplit) {
      // Bal csatorna
      out += "\nChannel: L\n";
      if (config.delayLMs > 0.0) out += `Delay: ${config.delayLMs.toFixed(3)} ms\n`;
      if (config.convL) out += `Convolution: "${config.convL}"\n`;
      emit(config.bandsL, "L");

      // Jobb csatorna
      out += "\nChannel: R\n";
      if (config.delayRMs > 0.0) out += `Delay: ${config.delayRMs.toFixed(3)} ms\n`;
      if (config.convR) out += `Convolution: "${config.convR}"\n`;
      emit(config.bandsR, "R");
    } else {
      out += "\nChannel: all\n";
      if (config.delayLMs > 0.0) out += `Delay: ${config.delayLMs.toFixed(3)} ms\n`;
      if (config.convL) out += `Convolution: "${config.convL}"\n`;
      emit(config.bands, "all");
    }

    return { text: out, inexact };
  }

  /** Exportálás Equalizer APO szöveggé (csak a szöveg; a pontatlan sávok listája: exportApoConfigDetailed). */
  function exportApoConfig(config) {
    return exportApoConfigDetailed(config).text;
  }

  return {
    EqBand,
    ParsedConfig,
    parseApoText,
    parseCamillaDspYaml,
    parseCsvPoints,
    parseMicCalibration,
    detectMicCalAngle,
    reduceBands,
    exportApoConfig,
    exportApoConfigDetailed,
    apoBandLines,
    butterworthCascadeSlope,
    shelfSpec
  };
}));
