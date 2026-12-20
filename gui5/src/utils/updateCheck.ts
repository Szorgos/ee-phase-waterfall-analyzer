/**
 * Frissítés-keresés az 5.0-s felületen: a legutóbbi GitHub-kiadás lekérdezése, a verziók összevetése és a napi egy
 * automatikus keresés. A viselkedés és a tárolt kulcsok a régi felületével (gui_integrated_system.html, UPD_*)
 * közösek, így a „ki van kapcsolva” és a „kihagyom ezt a verziót” választás mindkét felületen érvényes.
 * Azonosítót nem küld.
 */
import { create } from "zustand";
import { useAppStore } from "@/store/appStore";

/** Egyeznie kell az include/update_logic.hpp kRepo értékével (teszt ellenőrzi). */
export const UPD_REPO = "Szorgos/ee-phase-waterfall-analyzer";
export const UPD_API = `https://api.github.com/repos/${UPD_REPO}/releases/latest`;
export const UPD_PAGE = `https://github.com/${UPD_REPO}/releases/latest`;
export const UPD_RAW_BASE = `https://raw.githubusercontent.com/${UPD_REPO}`;

/** Ennél több pontnál verziónként csak az első pont látszik, a többi helyén az upd.more sor. */
export const UPD_MAX_NOTES = 10;
/** A whatsnew.json letöltési méretkorlátja (jelenleg ~710 kB; a túl nagy választ elutasítjuk). */
export const UPD_NOTES_MAX_BYTES = 2 * 1024 * 1024;

export const UPD_KEYS = {
  auto: "aqulify_upd_auto",
  last: "aqulify_upd_last",
  skip: "aqulify_upd_skip",
} as const;
// Az 5.0.0–5.0.2 felület saját kulcsai: a bennük tárolt választás is érvényes marad
const LEGACY_AUTO = "aq_upd_auto";
const LEGACY_SKIP = "aq_upd_skip";

export const UPD_INTERVAL_MS = 24 * 3600 * 1000;
/** Ennyivel az indulás után keres először (addigra a motor verziója is megérkezik). */
export const UPD_AUTO_DELAY_MS = 4000;

export type Release = { ver: string; tag: string; url: string };

export type WhatsNewVersion = {
  version: string;
  date?: string;
  notes?: Record<string, unknown>;
};

export type UpdateNoteGroup = {
  version: string;
  notes: string[];
  hidden: number;
};

export const useUpdateStore = create<{
  /** A felület által utoljára lekérdezett legfrissebb kiadás (lehet régebbi is a futó verziónál). */
  latest: Release | null;
  /** Az automatikus keresés újabb verziót talált, és az ablak még nem jelent meg. */
  popupPending: boolean;
  /** A munkamenetben letöltött whatsnew.json verziólistája (hiba vagy még nem futott kérésnél null). */
  notes: WhatsNewVersion[] | null;
  /** Az a címke, amelyre ebben a munkamenetben már elindult a whatsnew.json letöltése. */
  notesTag: string | null;
}>(() => ({ latest: null, popupPending: false, notes: null, notesTag: null }));

function read(key: string): string | null {
  try {
    return localStorage.getItem(key);
  } catch {
    return null;
  }
}

function write(key: string, value: string | null): void {
  try {
    if (value === null) localStorage.removeItem(key);
    else localStorage.setItem(key, value);
  } catch {
    // Figyelmen kívül hagyható
  }
}

export function readUpdAuto(): boolean {
  return read(UPD_KEYS.auto) !== "0" && read(LEGACY_AUTO) !== "0";
}

export function writeUpdAuto(on: boolean): void {
  write(UPD_KEYS.auto, on ? "1" : "0");
  write(LEGACY_AUTO, null);
}

export function isSkipped(ver: string): boolean {
  return read(UPD_KEYS.skip) === ver || read(LEGACY_SKIP) === ver;
}

export function skipVersion(ver: string): void {
  write(UPD_KEYS.skip, ver);
}

/** X.Y.Z, részenként 1–4 számjegy (mint a motorban: update::validVersion). */
function parseVersion(v: string): number[] | null {
  return /^\d{1,4}\.\d{1,4}\.\d{1,4}$/.test(v) ? v.split(".").map(Number) : null;
}

/** Két X.Y.Z verzió összehasonlítása (-1 / 0 / 1), érvénytelen alaknál null. */
export function compareVersions(a: string, b: string): number | null {
  const pa = parseVersion(a);
  const pb = parseVersion(b);
  if (!pa || !pb) return null;
  for (let i = 0; i < 3; i++) {
    if (pa[i] !== pb[i]) return pa[i]! < pb[i]! ? -1 : 1;
  }
  return 0;
}

/** Igaz, ha a GitHub kiadási címke (pl. v5.2.3 vagy 5.2.3) érvényes formátumú. */
export function validTagName(tag: string): boolean {
  return /^v?\d{1,4}\.\d{1,4}\.\d{1,4}$/.test(tag);
}

/** Igaz, ha mindkettő érvényes, és a latest szigorúan újabb a current-nél. */
export function isNewer(latest: string, current: string): boolean {
  const cmp = compareVersions(latest, current);
  return cmp !== null && cmp > 0;
}

/** A futó verzió: a motoré, ha ismert, különben a felületé. */
export function currentVersion(engineVersion: string | null = useAppStore.getState().engineVersion): string {
  return engineVersion && parseVersion(engineVersion) ? engineVersion : __AQULIFY_APP_VERSION__;
}

/** Csak a saját tároló kiadási oldala nyitható meg; minden más cím helyett üres. */
export function ownReleaseUrl(url: unknown): string {
  return typeof url === "string" && url.startsWith(`https://github.com/${UPD_REPO}/releases/`) ? url : "";
}

/** A saját tároló adott kiadási címkéjéhez tartozó whatsnew.json címe; érvénytelen címkénél null. */
export function releaseNotesUrl(tag: string): string | null {
  if (!validTagName(tag)) return null;
  return `${UPD_RAW_BASE}/${encodeURIComponent(tag)}/whatsnew.json`;
}

/** Egy verzió pontjai a választott nyelven (hiányzó vagy üres nyelvnél angolul, végül magyarul). */
export function resolveVersionNotes(entry: WhatsNewVersion | null | undefined, lang: string): string[] {
  if (!entry || !entry.notes || typeof entry.notes !== "object") return [];
  for (const code of [lang, "en", "hu"]) {
    const raw = entry.notes[code];
    if (!Array.isArray(raw)) continue;
    const cleaned = raw.filter((s): s is string => typeof s === "string" && s.trim().length > 0);
    if (cleaned.length > 0) return cleaned;
  }
  return [];
}

/**
 * A saját verzió (kizárva) és a célverzió (bezárva) közötti összes verzió pontjai, a legújabb elöl.
 * Ismeretlen saját verziónál csak a célverzió szerepel. Összesen UPD_MAX_NOTES pont fölött verziónként
 * csak az első pont látszik, a többi a hidden számlálóba kerül (upd.more).
 */
export function buildReleaseNoteGroups(
  list: WhatsNewVersion[] | null | undefined,
  from: string,
  to: string,
  lang: string
): UpdateNoteGroup[] {
  if (!Array.isArray(list) || !parseVersion(to)) return [];
  const knownFrom = parseVersion(from) !== null;
  const groups = list
    .filter((entry): entry is WhatsNewVersion => {
      if (!entry || typeof entry.version !== "string") return false;
      const cmpTo = compareVersions(entry.version, to);
      if (cmpTo === null || cmpTo > 0) return false;
      if (!knownFrom) return entry.version === to;
      const cmpFrom = compareVersions(entry.version, from);
      return cmpFrom !== null && cmpFrom > 0;
    })
    .sort((a, b) => (compareVersions(b.version, a.version) ?? 0))
    .map((entry) => ({ version: entry.version, notes: resolveVersionNotes(entry, lang), hidden: 0 }))
    .filter((g) => g.notes.length > 0);

  const total = groups.reduce((sum, g) => sum + g.notes.length, 0);
  if (total > UPD_MAX_NOTES) {
    for (const g of groups) {
      g.hidden = g.notes.length - 1;
      g.notes = g.notes.slice(0, 1);
    }
  }
  return groups;
}

/** A válasz szöveges beolvasása szigorú bájtméret-korláttal (streaming vagy UTF-8 méretellenőrzéssel). */
async function readResponseTextWithLimit(resp: Response, maxBytes: number): Promise<string | null> {
  const lenHeader = resp.headers?.get?.("content-length");
  if (lenHeader) {
    const declared = Number(lenHeader);
    if (Number.isFinite(declared) && declared > maxBytes) return null;
  }

  const reader = resp.body?.getReader?.();
  if (reader) {
    const chunks: Uint8Array[] = [];
    let total = 0;
    while (true) {
      const { done, value } = await reader.read();
      if (done) break;
      if (!value) continue;
      total += value.byteLength;
      if (total > maxBytes) {
        try {
          await reader.cancel();
        } catch {
          // Figyelmen kívül hagyható
        }
        return null;
      }
      chunks.push(value);
    }
    const merged = new Uint8Array(total);
    let offset = 0;
    for (const chunk of chunks) {
      merged.set(chunk, offset);
      offset += chunk.byteLength;
    }
    return new TextDecoder("utf-8").decode(merged);
  }

  const text = await resp.text();
  const byteLen = new TextEncoder().encode(text).byteLength;
  return byteLen > maxBytes ? null : text;
}

/** A legutóbbi kiadás lekérdezése; hálózati vagy tartalmi hibánál kivételt dob. */
export async function fetchLatestRelease(): Promise<Release> {
  const r = await fetch(UPD_API, { headers: { Accept: "application/vnd.github+json" }, cache: "no-store" });
  if (!r.ok) throw new Error(String(r.status));
  const rel = (await r.json()) as { tag_name?: string; html_url?: string };
  const rawTag = String(rel.tag_name ?? "");
  if (!validTagName(rawTag)) throw new Error("tag");
  const ver = rawTag.replace(/^v/, "");
  const release: Release = { ver, tag: rawTag, url: ownReleaseUrl(rel.html_url) || UPD_PAGE };
  write(UPD_KEYS.last, String(Date.now()));
  useUpdateStore.setState({ latest: release });
  return release;
}

/**
 * A megadott kiadási címke whatsnew.json listájának letöltése munkamenetenként legfeljebb egyszer.
 * Távoli gépnél, érvénytelen címkénél, hálózati hibánál, 404-nél, hibás JSON-nál vagy túl nagy válasznál
 * csendben null-t ad vissza, hibaüzenet nélkül.
 */
export async function fetchReleaseNotes(tag: string): Promise<WhatsNewVersion[] | null> {
  if (useAppStore.getState().activeTargetId !== "local") return null;
  const url = releaseNotesUrl(tag);
  if (!url) return null;

  const state = useUpdateStore.getState();
  if (state.notesTag === tag) return state.notes;

  // Indításkor rögtön megjelöljük a címkét, így párhuzamos vagy ismételt keresés sem indít újabb kérést
  useUpdateStore.setState({ notesTag: tag, notes: null });
  try {
    const r = await fetch(url, { cache: "no-store" });
    if (!r.ok) return null;
    const rawText = await readResponseTextWithLimit(r, UPD_NOTES_MAX_BYTES);
    if (rawText === null) return null;
    const parsed = JSON.parse(rawText) as { versions?: unknown };
    if (!parsed || typeof parsed !== "object" || !Array.isArray(parsed.versions)) return null;
    if (useAppStore.getState().activeTargetId !== "local") return null;
    const list = parsed.versions as WhatsNewVersion[];
    if (useUpdateStore.getState().notesTag === tag) {
      useUpdateStore.setState({ notes: list });
    }
    return list;
  } catch {
    return null;
  }
}

/**
 * Napi legfeljebb egy keresés, ha be van kapcsolva. Újabb, ki nem hagyott verziónál letölti az újdonságokat
 * és ablakot kér (popupPending); hiba esetén csendben marad. Távoli gép vezérlése közben nem keres.
 */
export async function runAutoUpdateCheck(): Promise<void> {
  if (!readUpdAuto() || useAppStore.getState().activeTargetId !== "local") return;
  const last = Number(read(UPD_KEYS.last)) || 0;
  if (Date.now() - last < UPD_INTERVAL_MS) return;
  try {
    const release = await fetchLatestRelease();
    if (isNewer(release.ver, currentVersion()) && !isSkipped(release.ver)) {
      await fetchReleaseNotes(release.tag);
      useUpdateStore.setState({ popupPending: true });
    }
  } catch {
    // Nincs hálózat: a következő indításkor újra próbálja
  }
}
