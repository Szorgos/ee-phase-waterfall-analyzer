/**
 * Online borítókeresés a Most szól nézethez (alapból KI, a Beállítások → Általános fülön kapcsolható).
 *
 * Forrás: MusicBrainz (nyílt zenei adatbázis, a keresés) + Cover Art Archive (a borítókép). Kulcs nem kell.
 * Csak az előadó, az album és a cím megy ki; más adat nem. Szabályok:
 *  - a MusicBrainz kérése szerint legfeljebb 1 kérés másodpercenként (itt 1,1 s), egyszerre egy;
 *  - csak nagy egyezésnél (pontszám ≥ 90 és az előadó neve is egyezik) cseréljük a képet, hogy ne jelenjen meg rossz borító;
 *  - az eredmény (a sikertelen keresés is) helyben tárolódik, így ugyanarra a számra nem kérdez újra;
 *  - hiba, időtúllépés vagy hálózat nélkül csendben az eredeti kép marad.
 */
import { useSyncExternalStore } from "react";

const STORAGE_ENABLED = "aq_cover_online";
const STORAGE_CACHE = "aq_cover_cache_v5"; // v5: több előadós cím (a v4 hiányai újra keresendők)

/** Kiadásváltozatot jelölő szavak (a felvétel ugyanaz, csak más kiadás). */
const EDITION_WORDS =
  "remaster(?:ed)?|mono|stereo|radio edit|single version|album version|deluxe|bonus track|remastered version";
const MB_API = "https://musicbrainz.org/ws/2/";
const CAA = "https://coverartarchive.org/";
const MIN_INTERVAL_MS = 1100;
const TIMEOUT_MS = 6000;
const MIN_SCORE = 90;
const CACHE_MAX = 300;
const HIT_TTL_MS = 90 * 24 * 3600 * 1000;
const MISS_TTL_MS = 7 * 24 * 3600 * 1000;
/** Ennél kisebb (rövidebb oldalú) helyi borító helyett keresünk jobbat. */
export const COVER_SMALL_PX = 800;

/* ---------- Beállítás (localStorage, a felületen azonnal frissül) ---------- */

const listeners = new Set<() => void>();

export function isCoverOnlineEnabled(): boolean {
  try {
    return localStorage.getItem(STORAGE_ENABLED) === "1";
  } catch {
    return false;
  }
}

export function setCoverOnlineEnabled(on: boolean): void {
  try {
    localStorage.setItem(STORAGE_ENABLED, on ? "1" : "0");
  } catch {
    // tárhely nélkül csak ebben a munkamenetben nem marad meg
  }
  listeners.forEach((l) => l());
}

export function useCoverOnlineEnabled(): boolean {
  return useSyncExternalStore(
    (cb) => {
      listeners.add(cb);
      return () => listeners.delete(cb);
    },
    isCoverOnlineEnabled,
    () => false,
  );
}

/* ---------- Szövegkezelés ---------- */

/** Kis- és nagybetűtől, ékezettől, írásjelektől független összevetéshez. */
export function normalizeName(s: string): string {
  return s
    .normalize("NFKD")
    .replace(/[̀-ͯ]/g, "")
    .toLowerCase()
    .replace(/&/g, " and ")
    .replace(/[^\p{L}\p{N}]+/gu, " ")
    .trim();
}

/** A videós címek szokásos kiegészítéseit levágja („(Official Video)”, „[Lyrics]”, „| HD” …). */
export function cleanTitle(s: string): string {
  return s
    .replace(/[([][^)\]]*\b(official|video|audio|lyrics?|visuali[sz]er|hd|4k|hq|clip|live session)\b[^)\]]*[)\]]/gi, " ")
    // Kiadásváltozat-toldalékok (ugyanaz a felvétel): „(2009 Remaster)”, „(Mono)”, „(Radio Edit)”, „(Deluxe …)” stb.
    // A „(Live …)” és a „(… Remix)” marad, mert az másik felvétel.
    .replace(new RegExp(`\\s*[([][^)\\]]*\\b(${EDITION_WORDS})\\b[^)\\]]*[)\\]]`, "gi"), (m) =>
      /\b(live|remix|mix)\b/i.test(m) ? m : " ",
    )
    // Kötőjeles változat a cím végén: „- 2009 Remaster”, „- Remastered Version”, „- Mono”.
    .replace(new RegExp(`\\s+[-–—]\\s+(\\d{4}\\s+)?(${EDITION_WORDS})\\b[^-–—]*$`, "i"), (m) =>
      /\b(live|remix|mix)\b/i.test(m) ? m : " ",
    )
    .replace(/\s[|•]\s.*$/, " ")
    .replace(/\s+/g, " ")
    .trim();
}

/** Albumkiadást jelölő szavak: „(New Extended Version)”, „(Deluxe)”, „(25th Anniversary Edition)” stb. */
const ALBUM_EDITION_WORDS =
  "extended|deluxe|remaster(?:ed)?|expanded|anniversary|bonus tracks?|special edition|collector['’]?s edition|edition";

/** Az albumnév a kiadástoldalékok nélkül; ha semmi nem maradna, az eredeti név. */
export function cleanAlbum(s: string): string {
  const out = s
    .replace(new RegExp(`\\s*[([][^)\\]]*\\b(${ALBUM_EDITION_WORDS})\\b[^)\\]]*[)\\]]`, "gi"), " ")
    .replace(new RegExp(`\\s+[-–—]\\s+[^-–—]*\\b(${ALBUM_EDITION_WORDS})\\b[^-–—]*$`, "i"), " ")
    .replace(/\s+/g, " ")
    .trim();
  return out || s.trim();
}

/** Lucene-lekérdezésbe idézőjelek közé tehető szöveg. */
export function luceneQuote(s: string): string {
  return '"' + s.replace(/[\\"]/g, "\\$&") + '"';
}

/** Az előadó egyezik-e: azonos, vagy az egyik a másik elején/egészében szerepel (pl. „X feat. Y”). */
export function artistMatches(wanted: string, credited: string): boolean {
  const a = normalizeName(wanted);
  const b = normalizeName(credited);
  if (!a || !b) return false;
  if (a === b || a.replace(/ /g, "") === b.replace(/ /g, "")) return true;
  return (` ${b} `.includes(` ${a} `) || ` ${a} `.includes(` ${b} `)) && Math.min(a.length, b.length) >= 3;
}

/* ---------- MusicBrainz-válaszok feldolgozása (tesztelhető, hálózat nélkül) ---------- */

interface MbArtistCredit {
  name?: string;
  joinphrase?: string;
  artist?: { name?: string };
}
interface MbReleaseGroup {
  id?: string;
  score?: number;
  title?: string;
  "primary-type"?: string;
  "secondary-types"?: string[];
  "artist-credit"?: MbArtistCredit[];
}
interface MbRelease {
  status?: string;
  date?: string;
  "artist-credit"?: MbArtistCredit[];
  "release-group"?: MbReleaseGroup;
}
interface MbRecording {
  score?: number;
  "artist-credit"?: MbArtistCredit[];
  releases?: MbRelease[];
}

function creditText(ac: MbArtistCredit[] | undefined): string {
  if (!Array.isArray(ac)) return "";
  return ac.map((c) => (c.name || c.artist?.name || "") + (c.joinphrase || "")).join("");
}

/** Másodlagos típusok, amelyek nem az előadó saját kiadását jelölik (válogatás, koncert, filmzene stb.). */
const EXCLUDED_SECONDARY = new Set(
  [
    "Compilation",
    "Live",
    "Soundtrack",
    "DJ-mix",
    "Mixtape/Street",
    "Remix",
    "Demo",
    "Interview",
    "Spokenword",
    "Audiobook",
    "Audio drama",
    "Field recording",
  ].map((s) => s.toLowerCase()),
);

/** Album-keresés találataiból a megfelelő kiadáscsoportok azonosítói, legjobb elöl (legfeljebb 3). */
export function pickReleaseGroups(json: unknown, artist: string, album = ""): string[] {
  const list = (json as { "release-groups"?: MbReleaseGroup[] })?.["release-groups"];
  if (!Array.isArray(list)) return [];
  const out: string[] = [];
  for (const rg of list) {
    if (!rg.id || (rg.score ?? 0) < MIN_SCORE) continue;
    if (!artistMatches(artist, creditText(rg["artist-credit"]))) continue;
    // Válogatás csak akkor jó, ha pontosan azt az albumot keressük.
    const compilation = (rg["secondary-types"] ?? []).some((s) => s.toLowerCase() === "compilation");
    if (compilation && (!album || normalizeName(cleanAlbum(album)) !== normalizeName(cleanAlbum(rg.title ?? "")))) continue;
    if (!out.includes(rg.id)) out.push(rg.id);
    if (out.length >= 3) break;
  }
  return out;
}

const PRIMARY_RANK: Record<string, number> = { album: 0, ep: 1, single: 2 };

/**
 * Felvétel-keresés találataiból kiadáscsoportok (legfeljebb 3). Csak az előadó saját, hivatalos kiadásai jönnek
 * szóba: a más előadójú (pl. „Various Artists”), nem hivatalos, válogatás-, koncert- stb. kiadások kiesnek
 * (koncertlemez csak akkor marad, ha a lejátszott cím is „live”). Rangsor: Album, EP, Single, egyéb; azon belül
 * a legkorábbi kiadás elöl, a dátum nélküliek a végén. Ha semmi nem marad, üres a lista (inkább semmi, mint rossz borító).
 */
export function pickRecordingGroups(json: unknown, artist: string, allowLive = false): string[] {
  const list = (json as { recordings?: MbRecording[] })?.recordings;
  if (!Array.isArray(list)) return [];
  const ranked: Array<{ id: string; type: number; status: number; date: string }> = [];
  for (const rec of list) {
    if ((rec.score ?? 0) < MIN_SCORE) continue;
    if (!artistMatches(artist, creditText(rec["artist-credit"]))) continue;
    for (const rel of rec.releases ?? []) {
      const rg = rel["release-group"];
      const id = rg?.id;
      if (!id) continue;
      const relCredit = creditText(rel["artist-credit"]);
      if (relCredit && !artistMatches(artist, relCredit)) continue;
      if (rel.status && rel.status !== "Official") continue;
      const sec = (rg["secondary-types"] ?? []).map((s) => s.toLowerCase());
      if (sec.some((s) => EXCLUDED_SECONDARY.has(s) && !(s === "live" && allowLive))) continue;
      ranked.push({
        id,
        type: PRIMARY_RANK[(rg["primary-type"] ?? "").toLowerCase()] ?? 3,
        status: rel.status ? 0 : 1,
        date: rel.date || "",
      });
    }
  }
  ranked.sort(
    (x, y) =>
      x.type - y.type ||
      x.status - y.status ||
      (x.date && y.date ? x.date.localeCompare(y.date) : x.date ? -1 : y.date ? 1 : 0),
  );
  const out: string[] = [];
  for (const r of ranked) {
    if (!out.includes(r.id)) out.push(r.id);
    if (out.length >= 3) break;
  }
  return out;
}

/* ---------- Gyorsítótár ---------- */

interface CacheEntry {
  u: string; // üres = nincs találat
  t: number;
}

function readCache(): Record<string, CacheEntry> {
  try {
    const raw = localStorage.getItem(STORAGE_CACHE);
    const obj = raw ? (JSON.parse(raw) as Record<string, CacheEntry>) : {};
    return obj && typeof obj === "object" ? obj : {};
  } catch {
    return {};
  }
}

function writeCache(key: string, url: string): void {
  try {
    const c = readCache();
    c[key] = { u: url, t: Date.now() };
    const keys = Object.keys(c);
    if (keys.length > CACHE_MAX) {
      keys.sort((a, b) => (c[a]?.t ?? 0) - (c[b]?.t ?? 0));
      for (const k of keys.slice(0, keys.length - CACHE_MAX)) delete c[k];
    }
    localStorage.setItem(STORAGE_CACHE, JSON.stringify(c));
  } catch {
    // tele a tárhely: legközelebb újra keres
  }
}

function cached(key: string): string | null | undefined {
  const e = readCache()[key];
  if (!e) return undefined;
  const ttl = e.u ? HIT_TTL_MS : MISS_TTL_MS;
  if (Date.now() - e.t > ttl) return undefined;
  return e.u || null;
}

/* ---------- Hálózat ---------- */

let queue: Promise<unknown> = Promise.resolve();
let lastRequestAt = 0;

/**
 * Egyszerre egy MusicBrainz-kérés, legalább 1,1 s különbséggel. A 503 (túl sok kérés) után egyszer,
 * 2 s múlva újrapróbálja.
 */
function mbGet(path: string): Promise<unknown> {
  const once = async (): Promise<Response> => {
    const wait = lastRequestAt + MIN_INTERVAL_MS - Date.now();
    if (wait > 0) await new Promise((r) => setTimeout(r, wait));
    lastRequestAt = Date.now();
    const ctl = new AbortController();
    const timer = setTimeout(() => ctl.abort(), TIMEOUT_MS);
    try {
      return await fetch(MB_API + path, { headers: { Accept: "application/json" }, signal: ctl.signal });
    } finally {
      clearTimeout(timer);
    }
  };
  const run = async () => {
    let r = await once();
    if (r.status === 503) {
      lastRequestAt = Date.now() + 2000 - MIN_INTERVAL_MS;
      r = await once();
    }
    if (!r.ok) throw new Error(String(r.status));
    return (await r.json()) as unknown;
  };
  const p = queue.then(run, run);
  queue = p.catch(() => undefined);
  return p;
}

/** Betölthető-e a kép (a Cover Art Archive 404-et ad, ha nincs borító). */
function probeImage(url: string): Promise<boolean> {
  return new Promise((resolve) => {
    const img = new Image();
    const timer = setTimeout(() => {
      img.src = "";
      resolve(false);
    }, TIMEOUT_MS * 2);
    img.onload = () => {
      clearTimeout(timer);
      resolve(img.naturalWidth > 1);
    };
    img.onerror = () => {
      clearTimeout(timer);
      resolve(false);
    };
    img.src = url;
  });
}

async function firstCover(groupIds: string[]): Promise<string | null> {
  for (const id of groupIds) {
    for (const size of ["1200", "500"]) {
      const url = `${CAA}release-group/${id}/front-${size}`;
      if (await probeImage(url)) return url;
    }
  }
  return null;
}

/** A kép rövidebb oldala képpontban (0, ha nem tölthető be). */
export function imageShortSide(src: string): Promise<number> {
  return new Promise((resolve) => {
    const img = new Image();
    img.onload = () => resolve(Math.min(img.naturalWidth, img.naturalHeight));
    img.onerror = () => resolve(0);
    img.src = src;
  });
}

/** A közreműködők jelölését levágja („X feat. Y” → „X”, „Dal (ft. Y)” → „Dal”). */
export function stripFeaturing(s: string): string {
  return s
    .replace(/\s*[([](feat\.?|ft\.?|featuring)\s[^)\]]*[)\]]/gi, "")
    .replace(/\s+(feat\.?|ft\.?|featuring)\s.*$/i, "")
    .trim();
}

/** Videós csatornanév → előadó: „DaftPunkVEVO” → „Daft Punk”, „Daft Punk - Topic” → „Daft Punk”, „X Official” → „X”. */
export function cleanChannel(s: string): string {
  let out = s.replace(/\s*-\s*topic$/i, "");
  if (/vevo$/i.test(out)) {
    // a VEVO-csatornák neve egybeírt: a kis-nagybetű határán szóközt teszünk
    out = out.replace(/vevo$/i, "").replace(/(\p{Ll})(\p{Lu})/gu, "$1 $2");
  }
  return out
    .replace(/\bofficial\b/gi, "")
    .replace(/\s+/g, " ")
    .trim();
}

/**
 * Több előadós név első előadója („Shakira, Burna Boy” / „A & B” / „A x B” → „Shakira” / „A”), vagy üres, ha a
 * név egyetlen előadó. Zenekarnévnél („Earth, Wind & Fire”) is bont, ezért csak a teljes név utáni tartalék.
 */
export function firstArtist(s: string): string {
  const parts = s.split(/\s*,\s*|\s+(?:&|\+|x|×|and|vs\.?)\s+/i).map((p) => p.trim());
  return parts.length > 1 && (parts[0]?.length ?? 0) >= 2 ? parts[0]! : "";
}

/**
 * Album nélküli forrásnál (pl. böngészőben szóló videó) a számcím-kereséshez legfeljebb három előadó–cím pár:
 *  1. ha a címben „Előadó - Dal” elválasztó van, annak két oldala;
 *  2. ha ott több előadó áll („A, B - Dal”), az első előadó a dallal;
 *  3. a (megtisztított) csatorna- vagy előadónév a teljes címmel.
 * Az előadó egyezését a találatnál továbbra is ellenőrizzük, így nem zenei videóhoz nem kerül borító.
 */
export function recordingCandidates(artist: string, title: string): Array<{ artist: string; title: string }> {
  const out: Array<{ artist: string; title: string }> = [];
  const add = (a: string, t: string) => {
    a = stripFeaturing(a).trim();
    t = stripFeaturing(cleanTitle(t)).trim();
    if (!a || !t) return;
    if (out.some((c) => normalizeName(c.artist) === normalizeName(a) && normalizeName(c.title) === normalizeName(t))) return;
    out.push({ artist: a, title: t });
  };
  // A bontás a már tisztított címen fut, így a „Dal - 2009 Remaster” nem ad hamis előadó–cím párt.
  title = cleanTitle(title);
  const m = /^(.+?)\s+[-–—]\s+(.+)$/.exec(title);
  if (m) {
    add(m[1]!, m[2]!);
    const first = firstArtist(stripFeaturing(m[1]!));
    if (first) add(first, m[2]!);
  }
  add(cleanChannel(artist) || artist, title);
  return out.slice(0, 3);
}

export interface CoverQuery {
  artist: string;
  album: string;
  title: string;
}

export function coverKey(q: CoverQuery): string {
  return [q.artist, q.album, cleanTitle(q.title)].map(normalizeName).join("|");
}

const inflight = new Map<string, Promise<string | null>>();

/**
 * Borító keresése az előadó + album (vagy cím) alapján. `null`, ha nincs biztos találat vagy hiba történt.
 * A hívó felel azért, hogy csak bekapcsolt beállításnál hívja.
 */
export function searchCover(q: CoverQuery): Promise<string | null> {
  const artist = q.artist.trim();
  const album = cleanAlbum(q.album);
  const title = cleanTitle(q.title);
  if (!artist || (!album && !title)) return Promise.resolve(null);
  const key = coverKey(q);
  const hit = cached(key);
  if (hit !== undefined) return Promise.resolve(hit);
  const running = inflight.get(key);
  if (running) return running;

  const job = (async (): Promise<string | null> => {
    let groups: string[] = [];
    let failed = false;
    try {
      if (album) {
        const qs = `releasegroup:${luceneQuote(album)} AND artist:${luceneQuote(artist)}`;
        groups = pickReleaseGroups(await mbGet(`release-group/?fmt=json&limit=5&query=${encodeURIComponent(qs)}`), artist, album);
      }
      if (!groups.length && title) {
        const allowLive = /\blive\b/i.test(q.title);
        for (const c of recordingCandidates(artist, title)) {
          const qs = `recording:${luceneQuote(c.title)} AND artist:${luceneQuote(c.artist)}`;
          groups = pickRecordingGroups(
            await mbGet(`recording/?fmt=json&limit=25&query=${encodeURIComponent(qs)}`),
            c.artist,
            allowLive,
          );
          if (groups.length) break;
        }
      }
    } catch {
      failed = true; // hálózati hiba: nem tároljuk, később újrapróbálja
    }
    const url = groups.length ? await firstCover(groups) : null;
    if (!failed) writeCache(key, url ?? "");
    return url;
  })().finally(() => inflight.delete(key));
  inflight.set(key, job);
  return job;
}
