#!/usr/bin/env node
/**
 * Paritás-összevető (asztali újradizájn, G0): két kigyűjtött listából „hiányzik / átkerült / új” lista.
 *
 * Kétféle listát ismer:
 * - vezérlők (a futó felületről, `kigyujto.mjs`): soronként
 *     nézet ⇥ panelhely ⇥ szerep ⇥ azonosító ⇥ név ⇥ állapot ⇥ műveletek ⇥ darab ⇥ út
 *   Egy vezérlő azonossága: szerep + azonosító (testid), azonosító híján szerep + név.
 * - motorüzenetek (`uzenetek.mjs`): soronként   típus ⇥ mezők ⇥ hívóhely (van / nincs)
 *
 * A szándékos áthelyezések fájlból jönnek (`tests/parity/alap/athelyezesek.json`). Ami az alapban megvolt, és az új
 * listában nincs a helyén, az „hiányzik”, kivéve ha az áthelyezési lista megnevezi az új helyét (vagy a tulajdonos
 * döntésével megszűnt). Ugyanazon nézeten belül más úton elérve (pl. lenyíló részbe került): „átkerült”, nem hiba.
 *
 * Parancssor:
 *   node osszevet.mjs vezerlok <alap.txt> <uj.txt> [--athelyezesek f.json] [--csak nezet1,nezet2] [--ki jelentes.txt]
 *   node osszevet.mjs uzenetek <alap.txt> <uj.txt> [--athelyezesek f.json] [--ki jelentes.txt]
 * Kilépési kód: 1, ha van „hiányzik” sor.
 */
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

/** A vezérlőlista beolvasása; a `#` kezdetű sor fejléc. */
export function vezerlokOlvas(szoveg) {
  const fej = [];
  const sorok = [];
  for (const l of szoveg.split(/\r?\n/)) {
    if (!l) continue;
    if (l.startsWith("#")) {
      fej.push(l);
      continue;
    }
    const [nezet, hely, szerep, azon, nev, allapot, muvelet, db, ut] = l.split("\t");
    sorok.push({
      nezet,
      hely,
      szerep,
      azon: azon || "-",
      nev: nev ?? "",
      allapot: allapot || "eng",
      muvelet: muvelet || "-",
      db: Number.parseInt(db ?? "1", 10) || 1,
      ut: ut || "alap",
    });
  }
  return { fej, sorok };
}

/** Egy vezérlő azonossága a két változat között. */
export function azonossag(s) {
  return `${s.szerep} ${s.azon !== "-" ? `#${s.azon}` : `„${s.nev}”`}`;
}

function csoportosit(sorok) {
  const m = new Map();
  for (const s of sorok) {
    const k = `${s.nezet}/${s.hely}`;
    if (!m.has(k)) m.set(k, new Map());
    const e = m.get(k);
    const id = azonossag(s);
    const elozo = e.get(id);
    if (!elozo) {
      e.set(id, { db: s.db, eng: s.allapot === "eng", muv: new Set(s.muvelet === "-" ? [] : s.muvelet.split(",")), ut: s.ut });
    } else {
      elozo.db += s.db;
      elozo.eng = elozo.eng || s.allapot === "eng";
      for (const x of s.muvelet === "-" ? [] : s.muvelet.split(",")) elozo.muv.add(x);
    }
  }
  return m;
}

/**
 * @param alap, uj  a `vezerlokOlvas(...).sorok` kimenete
 * @param athelyezesek  [{ regi, uj|null, nezet?, ujNezet?, ok, dontes }] – a `regi` és az `uj` azonosság (`azonossag`)
 * @param opts.csak  csak ezek a nézetek (részleges futás összevetéséhez)
 */
export function vezerlokOsszevet(alap, uj, athelyezesek = [], opts = {}) {
  const A = csoportosit(alap);
  const U = csoportosit(uj);
  const csak = opts.csak && opts.csak.length ? opts.csak : null;
  const holVan = new Map();
  for (const [k, e] of U) {
    for (const id of e.keys()) {
      if (!holVan.has(id)) holVan.set(id, new Set());
      holVan.get(id).add(k);
    }
  }
  const ki = { hianyzik: [], atkerult: [], uj: [] };
  for (const [k, e] of A) {
    const [nezet, hely] = k.split("/");
    if (csak && !csak.includes(nezet)) continue;
    const ue = U.get(k);
    if (!ue) {
      ki.hianyzik.push(`${k}\t(az egész egység)\tebben a nézetben ez a panelhely nincs meg az új listában (${e.size} elem)`);
      continue;
    }
    for (const [id, regi] of e) {
      const most = ue.get(id);
      if (!most) {
        const m = athelyezesek.find((x) => x.regi === id && (!x.nezet || x.nezet === nezet));
        if (m) {
          if (m.uj === null) {
            ki.atkerult.push(`${k}\t${id}\tmegszüntetve (döntés: ${m.dontes})`);
            continue;
          }
          const celNezet = m.ujNezet ?? nezet;
          const cel = [...(holVan.get(m.uj) ?? [])].filter((x) => x.startsWith(`${celNezet}/`));
          const jo = cel.includes(`${celNezet}/${hely}`) || cel.includes(`${celNezet}/-`) || (hely === "-" && cel.length > 0);
          if (jo) ki.atkerult.push(`${k}\t${id}\t→ ${celNezet}: ${m.uj} (szándékos: ${m.ok})`);
          else ki.hianyzik.push(`${k}\t${id}\taz áthelyezés célja nincs meg: ${celNezet}: ${m.uj}`);
          continue;
        }
        const mashol = [...(holVan.get(id) ?? [])].sort();
        ki.hianyzik.push(
          `${k}\t${id}\t${
            mashol.length
              ? `itt nincs; megvan: ${mashol.join(", ")} (az áthelyezési listán nem szerepel)`
              : `sehol nincs (régi út: ${regi.ut})`
          }`,
        );
        continue;
      }
      if (most.db < regi.db) ki.hianyzik.push(`${k}\t${id}\tkevesebb van: ${regi.db} → ${most.db}`);
      if (regi.eng && !most.eng) ki.hianyzik.push(`${k}\t${id}\tle van tiltva (az alapban engedélyezett)`);
      const nincsMuv = [...regi.muv].filter((x) => !most.muv.has(x)).sort();
      if (nincsMuv.length) ki.hianyzik.push(`${k}\t${id}\thiányzó művelet: ${nincsMuv.join(",")}`);
      if (most.ut !== regi.ut) ki.atkerult.push(`${k}\t${id}\t${regi.ut} → ${most.ut}`);
    }
  }
  for (const [k, e] of U) {
    const nezet = k.split("/")[0];
    if (csak && !csak.includes(nezet)) continue;
    const ae = A.get(k) ?? new Map();
    for (const [id, most] of e) if (!ae.has(id)) ki.uj.push(`${k}\t${id}\t${most.ut}`);
  }
  for (const l of Object.values(ki)) l.sort();
  return ki;
}

/** Az üzenetlista beolvasása: típus → { mezok, hivohely }. */
export function uzenetekOlvas(szoveg) {
  const m = new Map();
  for (const l of szoveg.split(/\r?\n/)) {
    if (!l || l.startsWith("#")) continue;
    const [tipus, mezok, hivo] = l.split("\t");
    m.set(tipus, {
      mezok: (mezok ?? "").split(",").filter(Boolean).map((x) => x.replace(/\?$/, "")),
      hivohely: (hivo ?? "van") !== "nincs",
    });
  }
  return m;
}

/** A felület által küldhető motorüzenetek összevetése; az `athelyezesek`: [{ regi: típus, uj: típus|null, ok, dontes }]. */
export function uzenetekOsszevet(alapSzoveg, ujSzoveg, athelyezesek = []) {
  const A = uzenetekOlvas(alapSzoveg);
  const U = uzenetekOlvas(ujSzoveg);
  const ki = { hianyzik: [], atkerult: [], uj: [] };
  for (const [tipus, regi] of A) {
    const most = U.get(tipus);
    if (!most) {
      const m = athelyezesek.find((x) => x.regi === tipus);
      if (m && m.uj === null) ki.atkerult.push(`${tipus}\tmegszüntetve (döntés: ${m.dontes})`);
      else if (m && U.has(m.uj)) ki.atkerult.push(`${tipus}\t→ ${m.uj} (szándékos: ${m.ok})`);
      else ki.hianyzik.push(`${tipus}\ta felület már nem tudja küldeni (nincs a ClientMessage-ben)`);
      continue;
    }
    const nincs = regi.mezok.filter((f) => !most.mezok.includes(f));
    if (nincs.length) ki.hianyzik.push(`${tipus}\thiányzó mező: ${nincs.join(", ")}`);
    if (regi.hivohely && !most.hivohely) ki.hianyzik.push(`${tipus}\tnincs hívóhelye a forrásban (a típus megvan, de semmi nem küldi)`);
  }
  for (const [tipus, most] of U) {
    const regi = A.get(tipus);
    if (!regi) ki.uj.push(`${tipus}\túj üzenettípus`);
    else {
      const ujMezo = most.mezok.filter((f) => !regi.mezok.includes(f));
      if (ujMezo.length) ki.uj.push(`${tipus}\túj mező: ${ujMezo.join(", ")}`);
    }
  }
  for (const l of Object.values(ki)) l.sort();
  return ki;
}

/** Egy testid vagy előtag (`x*`) jelen van-e a listában (ugyanaz a szabály, mint a `parity.test.ts`-ben). */
export function jelen(id, ids) {
  if (ids.includes(id)) return true;
  const elotag = id.endsWith("*");
  const sima = elotag ? id.slice(0, -1) : id;
  return ids.some((x) => {
    const xElotag = x.endsWith("*");
    const xSima = xElotag ? x.slice(0, -1) : x;
    if (xElotag && sima.startsWith(xSima)) return true;
    return elotag && xSima.startsWith(sima);
  });
}

export function jelentes(cim, ki) {
  const resz = (nev, l) => [`== ${nev} (${l.length})`, ...l.map((x) => `  ${x}`)];
  return [
    `# ${cim}`,
    ...resz("HIÁNYZIK", ki.hianyzik),
    ...resz("ÁTKERÜLT", ki.atkerult),
    ...resz("ÚJ", ki.uj),
    ki.hianyzik.length ? `EREDMÉNY: BUKIK – ${ki.hianyzik.length} „hiányzik” sor` : "EREDMÉNY: rendben, nincs „hiányzik” sor",
  ].join("\n");
}

const isMain = process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url);
if (isMain) {
  const [mod, alapF, ujF] = process.argv.slice(2);
  const opt = (n) => {
    const i = process.argv.indexOf(`--${n}`);
    return i > 0 ? process.argv[i + 1] : null;
  };
  if (!["vezerlok", "uzenetek"].includes(mod) || !alapF || !ujF) {
    console.error("Használat: node osszevet.mjs vezerlok|uzenetek <alap> <uj> [--athelyezesek f.json] [--csak a,b] [--ki f.txt]");
    process.exit(2);
  }
  const moves = opt("athelyezesek") ? JSON.parse(fs.readFileSync(opt("athelyezesek"), "utf8")) : {};
  const alapSz = fs.readFileSync(alapF, "utf8");
  const ujSz = fs.readFileSync(ujF, "utf8");
  const ki =
    mod === "vezerlok"
      ? vezerlokOsszevet(vezerlokOlvas(alapSz).sorok, vezerlokOlvas(ujSz).sorok, moves.vezerlok ?? [], {
          csak: opt("csak") ? opt("csak").split(",") : null,
        })
      : uzenetekOsszevet(alapSz, ujSz, moves.uzenetek ?? []);
  const szoveg = jelentes(`${mod}: ${alapF} ↔ ${ujF}${opt("csak") ? ` (csak: ${opt("csak")})` : ""}`, ki);
  if (opt("ki")) fs.writeFileSync(opt("ki"), `${szoveg}\n`);
  console.log(szoveg);
  process.exit(ki.hianyzik.length ? 1 : 0);
}
