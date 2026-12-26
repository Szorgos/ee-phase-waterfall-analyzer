/**
 * Mérések tára (`state.caps` „measurement_archive”): a régi szobamérések listája és kettő összevetése.
 *
 * A görbék a motortól ugyanazzal a 0 dB-es (középsávi) igazítással jönnek, mint a mérés eredménye; két mérés
 * összevetése ezért a hangszín változását mutatja, a hangerőét nem.
 */
import { interpLogDb } from "@/dsp/bassJoint";
import { meanDeviationDb, RESULT_DEVIATION_HI_HZ } from "@/dsp/roomResultView";

export const ARCHIVE_CAP = "measurement_archive";
export const hasArchiveCap = (caps: readonly string[]): boolean => caps.includes(ARCHIVE_CAP);

export interface ArchiveItem {
  id: string;
  name: string;
  auto?: boolean;
  /** Unix-másodperc; ismeretlennél hiányzik */
  measured_at?: number;
  saved_at?: number;
  points: number;
  verify_points?: number;
  channels?: string;
  output_name?: string;
  mic_name?: string;
  cal?: boolean;
  bytes?: number;
  broken?: boolean;
}

export interface ArchiveCurve {
  freq: number[];
  left_db: number[] | null;
  right_db: number[] | null;
  avg_db: number[];
  decay?: { bands_hz: number[]; t_s: (number | null)[] };
}

export const NAME_MAX_BYTES = 80;
/** A név a motor határáig: vezérlőkarakter nélkül, legfeljebb 80 bájt UTF-8. */
export function cleanName(name: string): string {
  let out = "";
  let bytes = 0;
  // eslint-disable-next-line no-control-regex
  for (const c of name.replace(/[\u0000-\u001f\u007f]/g, " ").trim()) {
    bytes += new TextEncoder().encode(c).length;
    if (bytes > NAME_MAX_BYTES) break;
    out += c;
  }
  return out.trim();
}

/** A legújabb elöl; az ismeretlen idejűek a végén. */
export const byDate = (a: ArchiveItem, b: ArchiveItem): number => itemTime(b) - itemTime(a) || (a.id < b.id ? 1 : -1);
export const itemTime = (i: ArchiveItem): number => i.measured_at || i.saved_at || 0; // a motor 0-t küld, ha az idő ismeretlen

/** A keresett szöveg minden szava szerepel a névben vagy a dátumban. */
export function matches(text: string, query: string): boolean {
  const plain = (s: string) => s.normalize("NFD").replace(/\p{M}/gu, "").toLowerCase();
  const hay = plain(text);
  return plain(query).split(/\s+/).filter(Boolean).every((w) => hay.includes(w));
}

/** Ebben a sávban keressük a legnagyobb változást (Hz). */
const CHANGE_LO = 30;
const DECAY_HZ = 1000;

export interface ArchiveDiff {
  freq: number[];
  /** B mínusz A (dB). */
  db: number[];
  biggest: { hz: number; db: number } | null;
  /** Átlagos eltérés a célgörbétől; `null`, ha nincs cél. */
  target: { a: number; b: number } | null;
  /** Lecsengés 1 kHz-en (s); `null`, ha valamelyik mérésben nincs meg. */
  decay: { a: number; b: number } | null;
}

export const decayAt = (c: ArchiveCurve, hz = DECAY_HZ): number | null => {
  const i = c.decay?.bands_hz.indexOf(hz) ?? -1;
  const v = i >= 0 ? c.decay!.t_s[i] : null;
  return typeof v === "number" && Number.isFinite(v) ? v : null;
};

export function compareMeasurements(a: ArchiveCurve, b: ArchiveCurve, target: { freqs: readonly number[]; dbs: readonly number[] } | null): ArchiveDiff {
  const freq = a.freq;
  const same = b.freq.length === freq.length && b.freq.every((f, i) => Math.abs(f - freq[i]!) < 1e-3 * f);
  const bdb = same ? b.avg_db : freq.map((f) => interpLogDb(b.freq, b.avg_db, f));
  const db = freq.map((_, i) => bdb[i]! - a.avg_db[i]!);
  let biggest: ArchiveDiff["biggest"] = null;
  freq.forEach((hz, i) => {
    if (hz < CHANGE_LO || hz > RESULT_DEVIATION_HI_HZ || !Number.isFinite(db[i]!)) return;
    if (!biggest || Math.abs(db[i]!) > Math.abs(biggest.db)) biggest = { hz, db: db[i]! };
  });
  let toTarget: ArchiveDiff["target"] = null;
  if (target && target.freqs.length > 1 && target.dbs.length === target.freqs.length) {
    const goal = freq.map((f) => interpLogDb(target.freqs, target.dbs, f));
    const [x, y] = [meanDeviationDb(freq, a.avg_db, goal, CHANGE_LO, RESULT_DEVIATION_HI_HZ), meanDeviationDb(freq, bdb, goal, CHANGE_LO, RESULT_DEVIATION_HI_HZ)];
    if (x !== null && y !== null) toTarget = { a: x, b: y };
  }
  const [da, dbb] = [decayAt(a), decayAt(b)];
  return { freq, db, biggest, target: toTarget, decay: da !== null && dbb !== null ? { a: da, b: dbb } : null };
}

/** A görbék szövege fájlba: Hz, átlag, és ha van, bal és jobb. */
export function curveText(title: string, c: ArchiveCurve): string {
  const cols = [c.avg_db, ...(c.left_db ? [c.left_db] : []), ...(c.right_db ? [c.right_db] : [])];
  const head = ["Hz", "avg_dB", ...(c.left_db ? ["left_dB"] : []), ...(c.right_db ? ["right_dB"] : [])];
  return [`# ${title}`, `# ${head.join("\t")}`, ...c.freq.map((f, i) => [f.toFixed(2), ...cols.map((v) => (Number.isFinite(v[i]!) ? v[i]!.toFixed(2) : ""))].join("\t"))].join("\n") + "\n";
}

export const megabytes = (bytes: number): number => bytes / (1024 * 1024);
