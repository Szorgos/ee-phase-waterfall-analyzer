/**
 * OPRA EQ-adatbázis (https://github.com/opra-project/OPRA): kész parametrikus fejhallgató-EQ-k gyártó → termék →
 * beállítás szerkezetben. Az adatok CC BY-SA 4.0 alatt állnak; a felület az OPRA-t linkkel, a beállítás szerzőjét
 * pedig hangsúlyosabban tünteti fel.
 *
 * - A tárolóba és a telepítőbe semmi nem kerül: a `database_v1.jsonl` fájlt KIZÁRÓLAG a felhasználó kattintására
 *   töltjük le, és a feldolgozott, tömör változatát a felhasználó gépén (IndexedDB) tartjuk meg.
 * - Ha az IndexedDB nem érhető el (vagy a mentés nem sikerül), az adatbázis csak a munkamenet végéig marad meg; ezt a
 *   felület kiírja.
 * - Az OPRA-logót (a feltüntetéshez) ugyanígy, az adatbázissal együtt, kattintásra töltjük le és tároljuk; ha nem
 *   jön le, a felület a szöveges hivatkozásnál marad.
 * - Az átvitel a meglévő `importApply` úton megy (`applyImportedConfig`), a WS-protokoll nem változik.
 */
import type { NormalizedImportResult, ImportSkippedLine } from "@/dsp/importApply";
import { MOTOR_MAX_EQ_BANDS, normBand } from "@/dsp/presets";
import type { EqBandPayload } from "@/ws/protocol";

export const OPRA_DB_URL = "https://raw.githubusercontent.com/opra-project/OPRA/main/dist/database_v1.jsonl";
export const OPRA_REPO_URL = "https://github.com/opra-project/OPRA";
export const OPRA_LICENSE_URL = "https://creativecommons.org/licenses/by-sa/4.0/";
/** Biztonsági felső határ a letöltésre (a fájl 2026-12-ben 12,6 MB). */
export const OPRA_MAX_BYTES = 64 * 1024 * 1024;
/**
 * Az OPRA-logó (a tároló `images/` mappájából; a README a böngészők feltüntetéséhez kéri). Nem csomagoljuk be: az
 * adatbázissal együtt, kattintásra töltjük le, és ugyanabba a helyi tárba kerül.
 */
export const OPRA_LOGO_URL = "https://raw.githubusercontent.com/opra-project/OPRA/main/images/opra_logo.png";
/** A logó 2026-12-ben 46 KB; ennél jóval nagyobb válasz nem logó. */
export const OPRA_LOGO_MAX_BYTES = 512 * 1024;

export type OpraSubtype = "over_the_ear" | "on_ear" | "in_ear" | "earbuds";

export interface OpraVendor {
  id: string;
  name: string;
}

export interface OpraProduct {
  id: string;
  vendorId: string;
  name: string;
  /** Az ismert altípusok egyike, különben üres. */
  subtype: OpraSubtype | "";
}

export interface OpraBand {
  type: string;
  frequency: number;
  gainDb?: number;
  q?: number;
  slope?: number;
}

export interface OpraEq {
  id: string;
  productId: string;
  author: string;
  details: string;
  /** A szerző forrása (pl. a mérés PDF-je), ha van. */
  link: string;
  gainDb: number;
  bands: OpraBand[];
}

export interface OpraDb {
  vendors: OpraVendor[];
  products: OpraProduct[];
  eqs: OpraEq[];
  /** Nem értelmezhető sorok (hibás JSON, hiányzó kötelező mező): pl. hiányos letöltésnél. */
  badLines: number;
  /** Kimaradt elemek, mert a hivatkozott termék vagy gyártó nincs a fájlban. */
  orphans: number;
}

export class OpraLoadError extends Error {
  constructor(
    public readonly kind: "network" | "http" | "parse" | "too_big",
    public readonly status?: number
  ) {
    super(kind === "http" ? `http_${status ?? 0}` : kind);
    this.name = "OpraLoadError";
  }
}

const SUBTYPES: ReadonlySet<string> = new Set(["over_the_ear", "on_ear", "in_ear", "earbuds"]);

function str(v: unknown): string {
  return typeof v === "string" ? v.trim() : "";
}

function num(v: unknown): number | undefined {
  return typeof v === "number" && Number.isFinite(v) ? v : undefined;
}

function parseBand(raw: unknown): OpraBand | null {
  if (!raw || typeof raw !== "object") return null;
  const b = raw as Record<string, unknown>;
  const type = str(b.type);
  const frequency = num(b.frequency);
  if (!type || frequency === undefined || frequency <= 0) return null;
  const out: OpraBand = { type, frequency };
  const g = num(b.gain_db);
  const q = num(b.q);
  const s = num(b.slope);
  if (g !== undefined) out.gainDb = g;
  if (q !== undefined) out.q = q;
  if (s !== undefined) out.slope = s;
  return out;
}

function parseEq(id: string, data: Record<string, unknown>): OpraEq | null {
  const productId = str(data.product_id);
  const author = str(data.author);
  const params = data.parameters as Record<string, unknown> | undefined;
  if (!productId || !author || !params || typeof params !== "object" || !Array.isArray(params.bands)) return null;
  const gainDb = params.gain_db === undefined ? 0 : num(params.gain_db);
  if (gainDb === undefined) return null;
  const bands: OpraBand[] = [];
  for (const rb of params.bands) {
    const b = parseBand(rb);
    // Egy hibás sáv az egész beállítást érvénytelenné teszi: csonka EQ-t nem kínálunk fel.
    if (!b) return null;
    bands.push(b);
  }
  return { id, productId, author, details: str(data.details), link: str(data.link), gainDb, bands };
}

const collator = new Intl.Collator("en", { sensitivity: "base", numeric: true });

/**
 * A `database_v1.jsonl` feldolgozása. Soronként egy elem: `{"type":"vendor"|"product"|"eq","id":…,"data":{…}}`;
 * az ismeretlen típusú elem kimarad (későbbi bővítés), a hibás sor a `badLines`-ba számít.
 * Hibát dob (`parse`), ha egyetlen használható beállítás sincs benne.
 */
export function parseOpraJsonl(text: string): OpraDb {
  const vendorsById = new Map<string, OpraVendor>();
  const productsById = new Map<string, OpraProduct>();
  const eqsRaw: OpraEq[] = [];
  let badLines = 0;

  let start = 0;
  while (start < text.length) {
    let end = text.indexOf("\n", start);
    if (end < 0) end = text.length;
    const line = text.slice(start, end).trim();
    start = end + 1;
    if (!line) continue;
    let o: unknown;
    try {
      o = JSON.parse(line);
    } catch {
      badLines++;
      continue;
    }
    if (!o || typeof o !== "object") {
      badLines++;
      continue;
    }
    const item = o as Record<string, unknown>;
    const id = str(item.id);
    const data = item.data as Record<string, unknown> | undefined;
    if (!id || !data || typeof data !== "object") {
      badLines++;
      continue;
    }
    if (item.type === "vendor") {
      const name = str(data.name);
      if (!name) badLines++;
      else vendorsById.set(id, { id, name });
    } else if (item.type === "product") {
      const name = str(data.name);
      const vendorId = str(data.vendor_id);
      if (!name || !vendorId) {
        badLines++;
        continue;
      }
      const st = str(data.subtype);
      productsById.set(id, { id, vendorId, name, subtype: SUBTYPES.has(st) ? (st as OpraSubtype) : "" });
    } else if (item.type === "eq") {
      const eq = parseEq(id, data);
      if (!eq) badLines++;
      else eqsRaw.push(eq);
    }
    // Más típus: nem hiba, csak nem használjuk
  }

  // Csak a teljes lánc (gyártó → termék → beállítás) marad meg
  let orphans = 0;
  const products: OpraProduct[] = [];
  for (const p of productsById.values()) {
    if (vendorsById.has(p.vendorId)) products.push(p);
    else orphans++;
  }
  const productIds = new Set(products.map((p) => p.id));
  const eqs: OpraEq[] = [];
  for (const e of eqsRaw) {
    if (productIds.has(e.productId)) eqs.push(e);
    else orphans++;
  }
  if (eqs.length === 0) throw new OpraLoadError("parse");

  const vendors = [...vendorsById.values()].sort((a, b) => collator.compare(a.name, b.name));
  products.sort((a, b) => collator.compare(a.name, b.name));
  return { vendors, products, eqs, badLines, orphans };
}

// ---------------------------------------------------------------------------
// Átalakítás a gui5 EQ-modelljére
// ---------------------------------------------------------------------------

/** LSP-típuskódok (ugyanazok, mint a `LEGACY_TYPES`-ban és az `import_parser.js`-ben). */
const T_PEAK = 1;
const T_HP = 2;
const T_HS = 3;
const T_LP = 4;
const T_LS = 5;
/** Motormódok: 6 = APO (egy másodfokú szakasz, 12 dB/okt), 2 = BWC (Butterworth-kaszkád). */
const MODE_APO = 6;
const MODE_BWC = 2;

function bandLine(b: OpraBand): string {
  const parts = [b.type, `${b.frequency} Hz`];
  if (b.gainDb !== undefined) parts.push(`${b.gainDb} dB`);
  if (b.q !== undefined) parts.push(`Q ${b.q}`);
  if (b.slope !== undefined) parts.push(`${b.slope} dB/oct`);
  return parts.join(" ");
}

/**
 * Egy OPRA-sáv → motorsáv, vagy kihagyás okkal (ugyanazokkal a `skip.*` kódokkal, mint a szöveges import).
 * - `peak_dip` → csúcs; `low_shelf` / `high_shelf` → polc (APO-mód, a Q a fájlé);
 * - `low_pass` / `high_pass`: 12 dB/okt → APO-mód (egy másodfokú szakasz, Q a fájlé vagy 0,707); 24 / 36 dB/okt →
 *   BWC-mód (Butterworth, q = 0; a 48 az OPRA-sémában nincs, de a motor tudja); 6, 18, 30 dB/okt kimarad, mert a
 *   motor nem tudja pontosan;
 * - `band_pass`, `band_stop` és minden más típus: NINCS MEGVALÓSÍTVA, a sáv megnevezve kimarad.
 */
export function opraBandToPayload(b: OpraBand): EqBandPayload | ImportSkippedLine {
  const line = bandLine(b);
  const gain = b.gainDb ?? 0;
  if (b.type === "peak_dip" || b.type === "low_shelf" || b.type === "high_shelf") {
    if (b.q === undefined) return { line, reason: "Hiányzik a jóság (Q)", code: "noQ" };
    const type = b.type === "peak_dip" ? T_PEAK : b.type === "low_shelf" ? T_LS : T_HS;
    return normBand({ type, mode: MODE_APO, slope: 0, freq: b.frequency, gain, q: b.q })!;
  }
  if (b.type === "low_pass" || b.type === "high_pass") {
    const type = b.type === "low_pass" ? T_LP : T_HP;
    const db = b.slope ?? 12;
    if (db === 12) {
      return normBand({ type, mode: MODE_APO, slope: 0, freq: b.frequency, gain: 0, q: b.q ?? 0.7071 })!;
    }
    if (db === 24 || db === 36 || db === 48) {
      if (b.q !== undefined && Math.abs(b.q - 0.7071) > 0.01) {
        return {
          line,
          reason: `A ${db} dB/okt-os szűrő egyedi Q-val nem támogatott (csak Butterworth, Q 0,707)`,
          code: "passSlopeQ",
          params: { db },
        };
      }
      return normBand({ type, mode: MODE_BWC, slope: db / 12 - 1, freq: b.frequency, gain: 0, q: 0 })!;
    }
    return {
      line,
      reason: `Nem támogatott meredekség: ${db} dB/okt (felül- és aluláteresztőnél csak 12, 24, 36 vagy 48)`,
      code: "passSlope",
      params: { db },
    };
  }
  return { line, reason: `Nem támogatott szűrőtípus: ${b.type}`, code: "type", params: { type: b.type } };
}

function isSkip(x: EqBandPayload | ImportSkippedLine): x is ImportSkippedLine {
  return typeof (x as ImportSkippedLine).line === "string";
}

/**
 * Egy OPRA-beállítás → a meglévő import út bemenete. A `gain_db` (teljes erősítés) a profil saját preampje lesz.
 * Az OPRA szerint a sávok fontossági sorrendben jönnek, és a kevesebb sávot tudó program a lista végét hagyja el:
 * a motorkorlát (32) fölötti sávok megnevezve kimaradnak.
 */
export function opraEqToImport(eq: OpraEq): NormalizedImportResult {
  const bandsL: EqBandPayload[] = [];
  const skipped: ImportSkippedLine[] = [];
  for (const b of eq.bands) {
    const r = opraBandToPayload(b);
    if (isSkip(r)) {
      skipped.push(r);
    } else if (bandsL.length >= MOTOR_MAX_EQ_BANDS) {
      skipped.push({
        line: bandLine(b),
        reason: `Legfeljebb ${MOTOR_MAX_EQ_BANDS} sáv lehet`,
        code: "max",
        params: { n: MOTOR_MAX_EQ_BANDS },
      });
    } else {
      bandsL.push(r);
    }
  }
  return {
    preamp: Math.max(-36, Math.min(24, eq.gainDb)),
    bandsL,
    bandsR: [],
    eqSplit: false,
    delayLMs: 0,
    delayRMs: 0,
    convL: null,
    convR: null,
    skipped,
    format: "OPRA",
  };
}

/** A mentett profil neve: gyártó, termék, szerző és (ha van) a részletek, hogy két beállítás ne írja felül egymást. */
export function opraPresetName(vendor: OpraVendor | undefined, product: OpraProduct, eq: OpraEq): string {
  const head = [vendor?.name, product.name].filter(Boolean).join(" ");
  const tail = [eq.author, eq.details].filter(Boolean).join(", ");
  return `${head} (${tail})`.slice(0, 120);
}

// ---------------------------------------------------------------------------
// Böngészés és keresés
// ---------------------------------------------------------------------------

export interface OpraIndex {
  db: OpraDb;
  vendorById: Map<string, OpraVendor>;
  productById: Map<string, OpraProduct>;
  /** Gyártónként a termékek, név szerint rendezve. */
  productsByVendor: Map<string, OpraProduct[]>;
  /** Termékenként a beállítások (szerző, majd részletek szerint). */
  eqsByProduct: Map<string, OpraEq[]>;
}

export function buildOpraIndex(db: OpraDb): OpraIndex {
  const vendorById = new Map(db.vendors.map((v) => [v.id, v] as const));
  const productById = new Map(db.products.map((p) => [p.id, p] as const));
  const productsByVendor = new Map<string, OpraProduct[]>();
  for (const p of db.products) {
    const arr = productsByVendor.get(p.vendorId);
    if (arr) arr.push(p);
    else productsByVendor.set(p.vendorId, [p]);
  }
  const eqsByProduct = new Map<string, OpraEq[]>();
  for (const e of db.eqs) {
    const arr = eqsByProduct.get(e.productId);
    if (arr) arr.push(e);
    else eqsByProduct.set(e.productId, [e]);
  }
  for (const arr of eqsByProduct.values()) {
    arr.sort((a, b) => collator.compare(a.author, b.author) || collator.compare(a.details, b.details));
  }
  return { db, vendorById, productById, productsByVendor, eqsByProduct };
}

/** Kisbetűs, ékezet nélküli alak a kereséshez. */
export function opraFold(s: string): string {
  return s.normalize("NFD").replace(/[̀-ͯ]/g, "").toLowerCase();
}

function tokens(query: string): string[] {
  return opraFold(query).split(/\s+/).filter(Boolean);
}

/** Gyártók, amelyek neve minden keresőszót tartalmaz (üres keresésnél mind). */
export function filterOpraVendors(index: OpraIndex, query: string): OpraVendor[] {
  const t = tokens(query);
  if (t.length === 0) return index.db.vendors;
  return index.db.vendors.filter((v) => {
    const n = opraFold(v.name);
    return t.every((x) => n.includes(x));
  });
}

/**
 * Termékek keresése: minden szónak szerepelnie kell a „gyártó + termék” névben. Ha `vendorId` adott, csak az ő
 * termékei között keres.
 */
export function searchOpraProducts(index: OpraIndex, query: string, vendorId?: string): OpraProduct[] {
  const t = tokens(query);
  const pool = vendorId ? (index.productsByVendor.get(vendorId) ?? []) : index.db.products;
  if (t.length === 0) return pool;
  return pool.filter((p) => {
    const n = opraFold(`${index.vendorById.get(p.vendorId)?.name ?? ""} ${p.name}`);
    return t.every((x) => n.includes(x));
  });
}

// ---------------------------------------------------------------------------
// Letöltés (csak kattintásra) és helyi másolat
// ---------------------------------------------------------------------------

/**
 * A JSONL letöltése és feldolgozása. Csak felhasználói kattintásra hívandó. Az `onProgress` a megkapott bájtokat
 * kapja (ha a böngésző tud folyamként olvasni).
 */
export async function downloadOpraDb(
  onProgress?: (bytes: number) => void,
  fetchImpl: typeof fetch = fetch
): Promise<OpraDb> {
  let resp: Response;
  try {
    resp = await fetchImpl(OPRA_DB_URL, { cache: "no-store" });
  } catch {
    throw new OpraLoadError("network");
  }
  if (!resp.ok) throw new OpraLoadError("http", resp.status);

  let text: string;
  try {
    const reader = resp.body && typeof resp.body.getReader === "function" ? resp.body.getReader() : null;
    if (reader) {
      const dec = new TextDecoder("utf-8");
      const parts: string[] = [];
      let bytes = 0;
      for (;;) {
        const { done, value } = await reader.read();
        if (done) break;
        bytes += value.byteLength;
        if (bytes > OPRA_MAX_BYTES) {
          void reader.cancel();
          throw new OpraLoadError("too_big");
        }
        parts.push(dec.decode(value, { stream: true }));
        onProgress?.(bytes);
      }
      parts.push(dec.decode());
      text = parts.join("");
    } else {
      text = await resp.text();
      if (text.length > OPRA_MAX_BYTES) throw new OpraLoadError("too_big");
      onProgress?.(text.length);
    }
  } catch (e) {
    if (e instanceof OpraLoadError) throw e;
    // Megszakadt átvitel
    throw new OpraLoadError("network");
  }
  return parseOpraJsonl(text);
}

const PNG_SIGNATURE = [0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a];

/**
 * PNG-ellenőrzés a fájl fejléce alapján: aláírás, az első blokk IHDR, és értelmes képméret. Nem PNG (pl. egy HTML
 * hibaoldal), üres vagy csonka adat: null. Így hamis vagy üres kép nem kerül a felületre.
 */
export function pngSize(buf: ArrayBuffer): { width: number; height: number } | null {
  const b = new Uint8Array(buf);
  if (b.length < 33) return null;
  for (let i = 0; i < PNG_SIGNATURE.length; i++) if (b[i] !== PNG_SIGNATURE[i]) return null;
  if (String.fromCharCode(b[12]!, b[13]!, b[14]!, b[15]!) !== "IHDR") return null;
  const dv = new DataView(buf);
  const width = dv.getUint32(16);
  const height = dv.getUint32(20);
  if (width < 1 || height < 1 || width > 10000 || height > 10000) return null;
  return { width, height };
}

/**
 * Az OPRA-logó letöltése (csak a felhasználó kattintására, az adatbázissal együtt). Soha nem dob: bármilyen hibánál
 * (hálózat, HTTP, nem PNG, túl nagy) null, és a felület a szöveges hivatkozásnál marad.
 */
export async function downloadOpraLogo(fetchImpl: typeof fetch = fetch): Promise<ArrayBuffer | null> {
  try {
    const resp = await fetchImpl(OPRA_LOGO_URL, { cache: "no-store" });
    if (!resp.ok) return null;
    const buf = await resp.arrayBuffer();
    if (buf.byteLength > OPRA_LOGO_MAX_BYTES) return null;
    return pngSize(buf) ? buf : null;
  } catch {
    return null;
  }
}

const IDB_NAME = "aqulify_opra";
const IDB_STORE = "db";
const IDB_KEY = "database_v1";
const IDB_LOGO_KEY = "logo_v1";

interface StoredOpra {
  v: 1;
  savedAt: string;
  db: OpraDb;
}

/** A munkamenet saját példánya (akkor is, ha a helyi mentés nem sikerült). */
let memory: { db: OpraDb; savedAt: string; saved: boolean } | null = null;

export function opraMemory(): { db: OpraDb; savedAt: string; saved: boolean } | null {
  return memory;
}

export function setOpraMemory(db: OpraDb, savedAt: string, saved: boolean): void {
  memory = { db, savedAt, saved };
}

function openIdb(): Promise<IDBDatabase | null> {
  return new Promise((resolve) => {
    try {
      if (typeof indexedDB === "undefined") {
        resolve(null);
        return;
      }
      const req = indexedDB.open(IDB_NAME, 1);
      req.onupgradeneeded = () => {
        if (!req.result.objectStoreNames.contains(IDB_STORE)) req.result.createObjectStore(IDB_STORE);
      };
      req.onsuccess = () => resolve(req.result);
      req.onerror = () => resolve(null);
      req.onblocked = () => resolve(null);
    } catch {
      resolve(null);
    }
  });
}

function isStoredOpra(x: unknown): x is StoredOpra {
  if (!x || typeof x !== "object") return false;
  const s = x as StoredOpra;
  return (
    s.v === 1 &&
    typeof s.savedAt === "string" &&
    !!s.db &&
    Array.isArray(s.db.vendors) &&
    Array.isArray(s.db.products) &&
    Array.isArray(s.db.eqs) &&
    s.db.eqs.length > 0
  );
}

async function idbGet(key: string): Promise<unknown> {
  const idb = await openIdb();
  if (!idb) return null;
  try {
    return await new Promise<unknown>((resolve) => {
      const tx = idb.transaction(IDB_STORE, "readonly");
      const req = tx.objectStore(IDB_STORE).get(key);
      req.onsuccess = () => resolve(req.result);
      req.onerror = () => resolve(null);
    });
  } catch {
    return null;
  } finally {
    idb.close();
  }
}

async function idbPut(key: string, value: unknown): Promise<boolean> {
  const idb = await openIdb();
  if (!idb) return false;
  try {
    return await new Promise<boolean>((resolve) => {
      const tx = idb.transaction(IDB_STORE, "readwrite");
      tx.objectStore(IDB_STORE).put(value, key);
      tx.oncomplete = () => resolve(true);
      tx.onerror = () => resolve(false);
      tx.onabort = () => resolve(false);
    });
  } catch {
    return false;
  } finally {
    idb.close();
  }
}

/** A helyi másolat (IndexedDB) beolvasása; nincs vagy hibás: null. Hálózatot nem használ. */
export async function readOpraCache(): Promise<{ db: OpraDb; savedAt: string } | null> {
  const v = await idbGet(IDB_KEY);
  return isStoredOpra(v) ? { db: v.db, savedAt: v.savedAt } : null;
}

/** A feldolgozott adatbázis mentése a gépre. Visszatérés: sikerült-e. */
export function writeOpraCache(db: OpraDb, savedAt: string): Promise<boolean> {
  const payload: StoredOpra = { v: 1, savedAt, db };
  return idbPut(IDB_KEY, payload);
}

/** A munkamenet saját logópéldánya (akkor is, ha a helyi mentés nem sikerült). */
let logoMemory: ArrayBuffer | null = null;

export function opraLogoMemory(): ArrayBuffer | null {
  return logoMemory;
}

export function setOpraLogoMemory(png: ArrayBuffer | null): void {
  logoMemory = png;
}

/** A logó helyi másolata; nincs, vagy nem érvényes PNG: null. Hálózatot nem használ. */
export async function readOpraLogoCache(): Promise<ArrayBuffer | null> {
  const v = (await idbGet(IDB_LOGO_KEY)) as { v?: number; png?: unknown } | null;
  if (!v || v.v !== 1 || !(v.png instanceof ArrayBuffer)) return null;
  return pngSize(v.png) ? v.png : null;
}

/** A logó mentése ugyanabba a helyi tárba, mint az adatbázis. Csak érvényes PNG kerül be. */
export function writeOpraLogoCache(png: ArrayBuffer): Promise<boolean> {
  if (!pngSize(png)) return Promise.resolve(false);
  return idbPut(IDB_LOGO_KEY, { v: 1, png });
}
