import { create } from "zustand";
import { RADIO_BROWSE_REQ, useRadioBrowse } from "@/store/radioBrowseStore";
import { translate, type LangCode } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useLyricsStore } from "@/store/lyricsStore";
import { useFilmStore } from "@/store/filmStore";
import { useSystemStore } from "@/store/systemStore";
import type { EngineStatusMessage, PlaylistUndo, ServerMessage, SmartPlaylistRules } from "@/ws/protocol";
import { sendEngineMessage } from "@/ws/session";

/**
 * A motor rádióhiba-kódjának szövege (`lib.r_<kód>`); ismeretlen kódnál általános szöveg a kóddal, nem a nyers
 * fordítási kulcs (a translate a hiányzó kulcsot adja vissza).
 */
export function radioErrorText(lang: LangCode, code: string | null | undefined): string {
  const c = String(code ?? "");
  const key = `lib.r_${c}`;
  const s = c ? translate(lang, key) : "";
  return s && s !== key ? s : translate(lang, "lib.r_other", { e: c || "?" });
}

/** A zenei mappák mentése után a sikerüzenet: csak a motor válasza (library a mappákkal) után jelenik meg. */
let rootsSavePending = false;

/** Egy albumlap mérete, és a motor válaszonkénti felső korlátja (music_library.cpp: albumsJson). */
const ALBUMS_PAGE = 60;
const ALBUMS_MAX_LIMIT = 500;

/** Futó rácsfrissítés: a már betöltött albumszámot kéri újra, és csak a teljes válasz után cserél (nincs villanás). */
let albumsRefresh: { want: number; items: AlbumSummary[] } | null = null;

export type LibrarySubTab = "albums" | "folders" | "films" | "lists" | "queue" | "radio";

/** Külső lejátszó léptetése után legfeljebb ennyi ideig tartjuk meg az előző dalt, amíg az új el nem indul. */
export const SKIP_HOLD_MS = 8000;
/** A tartás alatt egy új dalnak ennyi ideig változatlanul „szól” állapotban kell lennie, hogy megjelenjen. */
export const SKIP_CONFIRM_MS = 900;
/** Tekerés után ennyi ideig nem hisszük el a kért helytől eltérő jelentést: az még a tekerés előtt indulhatott. */
export const SEEK_HOLD_MS = 1500;
const SEEK_HOLD_TOLERANCE_S = 1;
/** Filmnél legfeljebb ennyi ideig áll a csúszka a kért helyen, amíg a tekerés megérkezik. */
export const SEEK_LAND_MS = 5000;

/** Egy dal azonosítása a kijelzéshez: alkalmazás + cím + előadó. */
function mediaTrackKey(md: { app?: unknown; title?: unknown; artist?: unknown }): string {
  const s = (v: unknown) => (typeof v === "string" ? v : "");
  return `${s(md.app)}\n${s(md.title)}\n${s(md.artist)}`;
}

// A léptetés utáni tartás belső állapota (a mediaAction nullázza): a tartás alatt szünetelőként látott dalok,
// és az a jelölt, amelyik épp „szól”, de még nem volt elég ideig változatlan.
const skipSeenPaused = new Set<string>();
let skipCandidate: { key: string; since: number } | null = null;

/**
 * A csúszka helye friss tekerés után: a kért hely marad, amíg a motor jelentése oda nem ér (vagy le nem jár a tartás).
 * Filmnél a tekerés megérkezéséig a hely áll (a motor is pontosan a kértet mondja), ezért nem is számoljuk tovább:
 * a jövőbe tett időbélyeg állítja meg a csúszkát.
 */
function positionAfterSeek(
  md: { app?: unknown; title?: unknown; artist?: unknown }, reported: number, playing: boolean, film: boolean, now: number,
): { position: number; positionAtMs: number } {
  const { seekHold } = usePlayerStore.getState();
  const real = { position: reported, positionAtMs: now };
  if (!seekHold) return real;
  const age = now - seekHold.at;
  if (mediaTrackKey(md) === seekHold.key) {
    if (film) {
      const off = reported - seekHold.pos;
      const landing = Math.abs(off) < 0.01;
      if (landing && !seekHold.seen) usePlayerStore.setState({ seekHold: { ...seekHold, seen: true } });
      const old = !seekHold.seen && (off < -0.1 || off > SEEK_HOLD_TOLERANCE_S);
      if ((landing && playing && age < SEEK_LAND_MS) || (old && age < SEEK_HOLD_MS)) return { position: seekHold.pos, positionAtMs: now + SEEK_HOLD_MS };
    } else {
      const expected = seekHold.pos + (playing ? age / 1000 : 0);
      if (age < SEEK_HOLD_MS && Math.abs(reported - expected) > SEEK_HOLD_TOLERANCE_S) return { position: expected, positionAtMs: now };
    }
  }
  usePlayerStore.setState({ seekHold: null });
  return real;
}

function resetSkipHold() {
  skipSeenPaused.clear();
  skipCandidate = null;
}

/** Igaz, ha ezt a médiaállapotot a léptetés utáni tartás miatt ki kell hagyni (a régi dal marad kint). */
function skipHoldBlocks(
  md: { app?: unknown; title?: unknown; artist?: unknown; playing?: unknown },
  prev: { skipHoldUntil: number; media: PlayerMediaSnapshot },
  now: number,
): boolean {
  if (now >= prev.skipHoldUntil) return false;
  const key = mediaTrackKey(md);
  if (key === mediaTrackKey(prev.media)) return false; // ugyanaz a dal (pl. szünet): átmegy
  if (!md.playing) {
    skipSeenPaused.add(key);
    skipCandidate = null;
    return true;
  }
  if (skipSeenPaused.has(key)) return true; // a másik forrás, csak épp „szól” jelzéssel jött
  if (!skipCandidate || skipCandidate.key !== key) {
    skipCandidate = { key, since: now };
    return true;
  }
  if (now - skipCandidate.since < SKIP_CONFIRM_MS) return true;
  // megerősítve: az új dal megjelenik, a tartás véget ér
  resetSkipHold();
  usePlayerStore.setState({ skipHoldUntil: 0 });
  return false;
}

export interface QueueItem {
  id: string;
  /** Zenénél nincs ilyen mező */
  kind?: "video";
  title: string;
  artist?: string;
  album?: string;
  duration?: number;
  /** Félbehagyott film helye (mp); csak listában, caps „playlist_edit” */
  position?: number;
  available?: boolean;
}

export interface LibraryRootError {
  path: string;
  error: string;
}

export interface LibraryInfo {
  rev: number;
  scanning: boolean;
  scanned: number;
  tracks: number;
  albums: number;
  folders: number;
  /** Az összes film; hiányzik, ha a motor nem ad filmet */
  videos?: number;
  /** A filmek adatainak változásszámlálója (caps „films”): ha más, a filmlistát újra kell kérni */
  films?: number;
  roots: string[];
  errors: LibraryRootError[];
  errorCount: number;
  skipped: number;
}

export interface AlbumSummary {
  id: string;
  title: string;
  artist?: string;
  various?: boolean;
  art?: boolean;
}

export interface AlbumTrack {
  id: string;
  track?: number;
  title: string;
  artist?: string;
  duration?: number;
  available?: boolean;
}

export interface AlbumDetail {
  id: string;
  title: string;
  artist?: string;
  various?: boolean;
  year?: number;
  art?: boolean;
  duration?: number;
  tracks: AlbumTrack[];
}

export interface FolderChild {
  id: string;
  name: string;
  tracks?: number;
  art?: boolean;
  /** Filmek az almappákkal együtt; hiányzik, ha a motor nem ad filmet */
  videos?: number;
  /** Csak filmes mappánál legfeljebb három film, a csempe kis képeihez */
  videoIds?: string[];
}

export interface FolderTrack {
  id: string;
  title: string;
  artist?: string;
  album?: string;
  duration?: number;
  available?: boolean;
}

export interface FolderDetail {
  id: string;
  name: string;
  folders: FolderChild[];
  tracks: FolderTrack[];
  /** A közvetlenül itt lévő filmek; hiányzik, ha a motor nem ad filmet (régi motor, macOS, vendég távirányító) */
  videos?: FolderFilm[];
}

/** Film a Zenetár egy mappájában. duration, position: 0, amíg nem játszották. */
export interface FolderFilm {
  id: string;
  title: string;
  duration: number;
  position: number;
}

export interface PlaylistSummary {
  id: string;
  name: string;
  smart?: boolean;
  count?: number;
  duration?: number;
  /** Hány film van benne (caps „playlist_edit”) */
  videos?: number;
}

export interface PlaylistDetail {
  id: string;
  name: string;
  smart?: boolean;
  rules?: SmartPlaylistRules;
  items: QueueItem[];
  /** Az elemek elérhetősége bejárás közben még változhat */
  scanning?: boolean;
  /** caps „playlist_edit”: a tartalom változatszáma és az utolsó visszavonható változás */
  rev?: number;
  undo?: PlaylistUndo;
}

export interface RadioStation {
  id: string;
  name: string;
  url: string;
}

export interface RadioSearchHit {
  name: string;
  url: string;
  codec?: string;
  bitrate?: number;
  country?: string;
  /** A katalógus műfajcímkéi, vesszővel */
  tags?: string;
}

export interface RadioStatus {
  rev?: number;
  state?: string;
  station?: string;
  error?: string;
  codec?: string;
  bitrate?: number;
  catalog?: boolean;
  /** Belehallgatásnál (`station: "try"`) a folyam címe */
  url?: string;
  /** A motor tud műfaj, ország és minőség szerint, laponként böngészni, és belehallgatni (`radio_try`) */
  browse?: boolean;
}

export interface BrowseFolderEntry {
  name: string;
  path: string;
}

export interface PlayerMediaSnapshot {
  available: boolean;
  live: boolean;
  app: string;
  title: string;
  artist: string;
  album: string;
  playing: boolean;
  position: number;
  positionAtMs: number;
  duration: number;
  /** Film (a motor `kind: "video"` jelzése). */
  film?: boolean;
  artId: string;
  fmt: { rate?: number; bits?: number; dsd?: number } | null;
  can: {
    play: boolean;
    pause: boolean;
    previous: boolean;
    next: boolean;
    seek: boolean;
  };
}

let radioSearchSeq = 1;
/** Eddig várunk a katalógus válaszára: a motor egy megszakított keresésre (pl. közben a telefon is keresett) nem felel. */
export const RADIO_SEARCH_TIMEOUT_MS = 20000;
let radioSearchTimer: ReturnType<typeof setTimeout> | null = null;
const clearRadioSearchTimer = () => {
  if (radioSearchTimer) clearTimeout(radioSearchTimer);
  radioSearchTimer = null;
};
const artPending = new Set<string>();
const artQueue: string[] = [];
const ART_PARALLEL = 4;

function pumpArtQueue(): void {
  while (artPending.size < ART_PARALLEL && artQueue.length > 0) {
    const id = artQueue.shift()!;
    if (artPending.has(id)) continue;
    artPending.add(id);
    sendEngineMessage({ type: "library_art", id });
  }
}

/** Visszavonás egy listában; `brief`: a lista nincs megnyitva, elég a rövid válasz. */
export function sendPlaylistUndo(id: string, step: number, brief = false): void {
  usePlayerStore.setState({ listUndoPending: true });
  sendEngineMessage({ type: "playlist_undo", id, step, ...(brief ? { brief: true } : {}) });
}

/** Egy válasz jött a sorba tételre: a visszajelzés az utolsó után jelenik meg, és csak akkor „kész”, ha mind sikerült. */
function queueAddAnswered(count: number, ok: boolean): void {
  const p = usePlayerStore.getState().queueAddPending;
  if (!p || (ok && count <= p.count)) return;   // nem erre jött: a sor más okból frissült
  const failed = p.failed || !ok, left = p.left - 1;
  usePlayerStore.setState({ queueAddPending: left > 0 ? { left, count, failed } : null });
  if (left > 0) return;
  useSystemStore.getState().showToast(translate(useAppStore.getState().lang, failed ? "lib.queueFailed" : "lib.queued"), failed ? "warn" : "ok");
}

export interface PlayerLibraryState {
  // Lejátszó & hangerő (F-046, F-047)
  media: PlayerMediaSnapshot;
  mediaArtUrl: string | null;
  volumeAvailable: boolean;
  volumeLevel: number; // 0..1
  volumeMuted: boolean;
  playHoldUntil: number;
  playHoldVal: boolean;
  /** Léptetés utáni tartás vége (ms); lásd SKIP_HOLD_MS. */
  skipHoldUntil: number;
  /** Léptetés közben a megállított lejátszási pozíció (mp); null, ha nincs folyamatban léptetés. */
  mediaSwitchPos: number | null;
  /** Az utolsó tekerés kért helye, amíg a motor vissza nem igazolta; lásd SEEK_HOLD_MS. */
  seekHold: { key: string; pos: number; at: number; seen?: boolean } | null;
  volHoldUntil: number;

  // Sor (F-048, F-049, F-055)
  queueRev: number;
  queueIndex: number;
  queueRepeat: "off" | "all" | "one";
  queueShuffle: boolean;
  queueCount: number;
  queueItems: QueueItem[];
  queuePanelInSound: boolean; // F-048: Hangzás inspektorában sor mutatása lánc helyett

  // Zenetár (F-051 – F-059)
  libTab: LibrarySubTab;
  libraryInfo: LibraryInfo;
  libraryError: string | null;
  albumsTotal: number;
  albums: AlbumSummary[];
  albumsLoading: boolean;
  /** A zenetár azon változata (library.rev), amelyhez az albumokat utoljára kértük; -1: elavult. */
  albumsRev: number;
  currentAlbum: AlbumDetail | null;
  currentFolder: FolderDetail | null;
  folderTrail: Array<{ id: string; name: string }>;
  artCache: Record<string, string>;

  // Listák (F-054)
  playlistsRev: number;
  playlists: PlaylistSummary[];
  currentPlaylist: PlaylistDetail | null;
  /** Folyamatban lévő hozzáadás egy listához (id: null = új lista): a visszajelzés a motor válasza után jelenik meg */
  listAddPending: { id: string | null; name: string } | null;
  /** Folyamatban lévő törlés a megnyitott listából; ugyanígy a válasz után szól */
  listRemovePending: { id: string; count: number } | null;
  /** Visszavonás úton: ha a motor elutasítja, azt ki kell írni */
  listUndoPending: boolean;
  /**
   * A lista szerkesztése úton (hány válasz hiányzik, mikor indult). Amíg meg nem jön, a sorszámok és a változatszám
   * régiek: a következő szerkesztés addig nem mehet. `done`: a válasz utáni teendő (a kijelölés követi a mozgatott elemeket).
   */
  listEditPending: { left: number; at: number; done?: (items: readonly QueueItem[]) => void } | null;
  /** Sorba tétel úton: hány válasz hiányzik, és mennyi elem volt a sorban */
  queueAddPending: { left: number; count: number; failed: boolean } | null;

  // Rádió (F-056)
  radioRev: number;
  radioCatalog: boolean;
  radioItems: RadioStation[];
  radioStatus: RadioStatus;
  radioSearchReq: string;
  /** A legutóbb elküldött keresőszöveg */
  radioSearchQ: string;
  radioSearching: boolean;
  radioSearchError: string | null;
  radioSearchResults: RadioSearchHit[];
  /** A látható találatokhoz (vagy hibához) tartozó keresőszöveg; üres: még nem volt keresés */
  radioSearchedQ: string;

  // Motor-oldali mappatallózó (F-059)
  browsePath: string;
  browseFolders: BrowseFolderEntry[];
  browseLoading: boolean;
  browseError: string | null;

  // Bejövő WS üzenetek feldolgozása
  ingestServerMessage: (msg: ServerMessage) => void;

  // Lejátszó akciók
  togglePlay: () => void;
  mediaAction: (action: "previous" | "next" | "stop") => void;
  seekTo: (positionSec: number) => void;
  setVolumeLevel: (level01: number) => void;
  toggleMute: () => void;
  setQueuePanelInSound: (open: boolean) => void;

  // Sor akciók
  requestQueue: () => void;
  queueJump: (index: number) => void;
  /** Zenefájl megnyitása erről a gépről, a Zenetáron kívülről is */
  openMusicFile: (path: string) => void;
  queueMove: (from: number, to: number) => void;
  queueRemove: (index: number) => void;
  queueClear: () => void;
  cycleRepeat: () => void;
  toggleShuffle: () => void;
  queuePlaySource: (source: "album" | "folder" | "playlist" | "tracks", opts: { id?: string; ids?: string[]; start?: string; shuffle?: boolean }) => void;
  queueLoadPlaylist: (id: string) => void;
  queueAddSource: (next: boolean, source: "album" | "folder" | "playlist" | "tracks", opts: { id?: string; ids?: string[] }) => void;

  // Zenetár akciók
  setLibTab: (tab: LibrarySubTab) => void;
  requestLibraryInfo: () => void;
  loadAlbums: (offset?: number, append?: boolean) => void;
  /** A rács frissítése, ha a zenetár az utolsó kérés óta változott; egyébként nem kér semmit. */
  refreshAlbums: () => void;
  /** Megszakadt kapcsolat: a függő albumkérésre nem jön válasz, újracsatlakozáskor frissíteni kell. */
  markAlbumsStale: () => void;
  openAlbum: (id: string) => void;
  closeAlbum: () => void;
  openFolder: (id: string, name?: string) => void;
  goFolderUp: () => void;
  /** A nyitott mappa újrakérése (a zenetár változott, vagy egy film helye) */
  refreshFolder: () => void;
  /** Filmek indítása az azonosítójukkal, a megadott sorrendben */
  playFilms: (ids: string[], shuffle?: boolean) => void;
  requestArt: (id: string) => void;
  saveLibraryRoots: (roots: string[]) => void;
  rescanLibrary: () => void;
  browseServerPath: (path: string) => void;

  // Lista akciók
  requestPlaylists: () => void;
  openPlaylist: (id: string) => void;
  closePlaylist: () => void;
  createPlaylist: (opts: { name: string; source?: "queue" | "album" | "folder" | "tracks"; id?: string; ids?: string[]; rules?: SmartPlaylistRules }) => void;
  updatePlaylist: (id: string, patch: { name?: string; rules?: SmartPlaylistRules }) => void;
  deletePlaylist: (id: string) => void;


  // Rádió akciók
  requestRadioList: () => void;
  playRadio: (id: string) => void;
  tryRadio: (name: string, url: string) => void;
  stopRadio: () => void;
  setRadioCatalog: (on: boolean) => void;
  searchRadio: (query: string) => void;
  clearRadioSearch: () => void;
  addRadioStation: (name: string, url: string) => void;
  updateRadioStation: (id: string, patch: { name?: string; url?: string }) => void;
  removeRadioStation: (id: string) => void;
  moveRadioStation: (from: number, to: number) => void;
}

const DEFAULT_MEDIA: PlayerMediaSnapshot = {
  available: false,
  live: false,
  app: "",
  title: "",
  artist: "",
  album: "",
  playing: false,
  position: 0,
  positionAtMs: 0,
  duration: 0,
  artId: "",
  fmt: null,
  can: { play: false, pause: false, previous: false, next: false, seek: false },
};

/** A motor egy kérésben ennyi tételt vesz a sorba (library_bridge.hpp, messageItems). */
const MAX_FILMS_PLAY = 1000;
/** A `videos` kérése nélkül a motor a filmeket nem sorolja fel (a régi kliensek miatt). */
const askFolder = (id: string) => sendEngineMessage({ type: "library_folder", id, videos: true });

const DEFAULT_LIB_INFO: LibraryInfo = {
  rev: 0,
  scanning: false,
  scanned: 0,
  tracks: 0,
  albums: 0,
  folders: 0,
  roots: [],
  errors: [],
  errorCount: 0,
  skipped: 0,
};

export const usePlayerStore = create<PlayerLibraryState>((set, get) => ({
  media: DEFAULT_MEDIA,
  mediaArtUrl: null,
  volumeAvailable: false,
  volumeLevel: 1,
  volumeMuted: false,
  playHoldUntil: 0,
  playHoldVal: false,
  skipHoldUntil: 0,
  mediaSwitchPos: null,
  seekHold: null,
  volHoldUntil: 0,

  queueRev: -1,
  queueIndex: -1,
  queueRepeat: "off",
  queueShuffle: false,
  queueCount: 0,
  queueItems: [],
  queuePanelInSound: false,

  libTab: "albums",
  libraryInfo: DEFAULT_LIB_INFO,
  libraryError: null,
  albumsTotal: 0,
  albums: [],
  albumsLoading: false,
  albumsRev: -1,
  currentAlbum: null,
  currentFolder: null,
  folderTrail: [],
  artCache: {},

  playlistsRev: -1,
  playlists: [],
  currentPlaylist: null,
  listAddPending: null,
  listRemovePending: null,
  listUndoPending: false,
  listEditPending: null,
  queueAddPending: null,

  radioRev: -1,
  radioCatalog: false,
  radioItems: [],
  radioStatus: {},
  radioSearchReq: "",
  radioSearchQ: "",
  radioSearching: false,
  radioSearchError: null,
  radioSearchResults: [],
  radioSearchedQ: "",

  browsePath: "",
  browseFolders: [],
  browseLoading: false,
  browseError: null,

  ingestServerMessage: (msg) => {
    const now = Date.now();

    if (msg.type === "player_result") {   // a zenefájl megnyitásának válasza
      if ((msg as { ok?: boolean }).ok === true) useAppStore.getState().setActiveView("cover");
      else useSystemStore.getState().showToast(translate(useAppStore.getState().lang, "open.musicFailed"), "error", 6000);
      return;
    }

    if (msg.type === "status") {
      const st = msg as EngineStatusMessage;
      const prev = get();

      // Media állapot. Külső lejátszó léptetésekor (pl. YouTube) a forrás egy pillanatra nem szól, és a rendszer
      // addig egy másik forrás (pl. egy másik, szüneteltetett lap) címét és képét adhatja, akár még a régi
      // „szól” állapottal. A tartás alatt más dal csak akkor jelenik meg, ha szól, nem volt már szünetelő
      // átmenet, és SKIP_CONFIRM_MS ideig változatlan; addig a régi cím és borító marad.
      const skipTransient = st.media ? skipHoldBlocks(st.media, prev, now) : false;
      // A léptetés alatt álló csúszka akkor indul újra, ha az új dal megjelent, a tartás lejárt, vagy ugyanaz a
      // dal indult elölről (pl. a ⏮ az elejére ugrik).
      const switchPos = get().mediaSwitchPos;
      if (st.media && !skipTransient && switchPos !== null) {
        const sameTrack = mediaTrackKey(st.media) === mediaTrackKey(prev.media);
        const restarted =
          sameTrack && Boolean(st.media.playing) && typeof st.media.position === "number" && st.media.position + 2 < switchPos;
        if (now >= get().skipHoldUntil || !sameTrack || restarted) {
          set({ mediaSwitchPos: null, ...(restarted ? { skipHoldUntil: 0 } : {}) });
          if (restarted) resetSkipHold();
        }
      }
      if (st.media && !skipTransient) {
        const md = st.media;
        const holdingPlay = now < prev.playHoldUntil;
        const nextPlaying = holdingPlay ? prev.playHoldVal : Boolean(md.playing);
        const film = (md as { kind?: unknown }).kind === "video";
        const nextArtId = typeof md.art === "string" ? md.art : "";
        const artChanged = nextArtId !== prev.media.artId;

        set({
          media: {
            available: Boolean(md.available),
            live: Boolean(md.live),
            app: typeof md.app === "string" ? md.app : "",
            title: typeof md.title === "string" ? md.title : "",
            artist: typeof md.artist === "string" ? md.artist : "",
            album: typeof md.album === "string" ? md.album : "",
            playing: nextPlaying,
            ...positionAfterSeek(md, typeof md.position === "number" ? md.position : 0, nextPlaying, film, now),
            film,
            duration: typeof md.duration === "number" ? md.duration : 0,
            artId: nextArtId,
            fmt: md.fmt ?? null,
            can: {
              play: Boolean(md.can?.play),
              pause: Boolean(md.can?.pause),
              previous: Boolean(md.can?.previous ?? md.can?.prev),
              next: Boolean(md.can?.next),
              seek: Boolean(md.can?.seek),
            },
          },
          ...(artChanged ? { mediaArtUrl: null } : {}),
        });
        useLyricsStore.getState().follow(md.available && typeof md.lyrics === "string" ? md.lyrics : "", now);

        if (artChanged && nextArtId) {
          sendEngineMessage({ type: "get_media_art", id: nextArtId });
        }
      }

      // Hangerő (status.volume)
      if (st.volume && typeof st.volume === "object") {
        if (now >= prev.volHoldUntil) {
          set({
            volumeAvailable: true,
            volumeLevel:
              typeof st.volume.level === "number" && Number.isFinite(st.volume.level)
                ? Math.max(0, Math.min(1, st.volume.level))
                : prev.volumeLevel,
            volumeMuted: Boolean(st.volume.muted),
          });
        } else if (!prev.volumeAvailable) {
          set({ volumeAvailable: true });
        }
      }

      // Sor revízió
      if (st.queue && typeof st.queue === "object") {
        const q = st.queue;
        const revChanged = typeof q.rev === "number" && q.rev !== prev.queueRev;
        const idxChanged = typeof q.index === "number" && q.index !== prev.queueIndex;
        set({
          queueIndex: typeof q.index === "number" ? q.index : prev.queueIndex,
          queueRepeat: q.repeat ?? prev.queueRepeat,
          queueShuffle: typeof q.shuffle === "boolean" ? q.shuffle : prev.queueShuffle,
          queueCount: typeof q.count === "number" ? q.count : prev.queueCount,
        });
        if (revChanged || idxChanged) {
          sendEngineMessage({ type: "queue_get" });
        }
      }

      // Zenetár állapot
      if (st.library && typeof st.library === "object") {
        const lib = st.library;
        const revChanged = typeof lib.rev === "number" && lib.rev !== prev.libraryInfo.rev;
        set({
          libraryInfo: {
            ...prev.libraryInfo,
            rev: typeof lib.rev === "number" ? lib.rev : prev.libraryInfo.rev,
            scanning: Boolean(lib.scanning),
            scanned: typeof lib.scanned === "number" ? lib.scanned : prev.libraryInfo.scanned,
            tracks: typeof lib.tracks === "number" ? lib.tracks : prev.libraryInfo.tracks,
            albums: typeof lib.albums === "number" ? lib.albums : prev.libraryInfo.albums,
            videos: typeof lib.videos === "number" ? lib.videos : prev.libraryInfo.videos,
            films: typeof lib.films === "number" ? lib.films : prev.libraryInfo.films,
            errorCount: typeof lib.errorCount === "number" ? lib.errorCount : prev.libraryInfo.errorCount,
            skipped: typeof lib.skipped === "number" ? lib.skipped : prev.libraryInfo.skipped,
          },
        });
        if (revChanged) {
          sendEngineMessage({ type: "library_info" });
        }
      }

      // Listák revízió
      if (st.playlists && typeof st.playlists.rev === "number" && st.playlists.rev !== prev.playlistsRev) {
        sendEngineMessage({ type: "playlist_list" });
      }

      // Rádió állapot
      if (st.radio && typeof st.radio === "object") {
        const r = st.radio;
        const revChanged = typeof r.rev === "number" && r.rev !== prev.radioRev;
        set({
          radioStatus: r,
          radioCatalog: typeof r.catalog === "boolean" ? r.catalog : prev.radioCatalog,
        });
        if (revChanged) {
          sendEngineMessage({ type: "radio_list" });
        }
      }
      return;
    }

    if (msg.type === "media_art") {
      const m = msg as { id?: string; data?: string; mime?: string; url?: string };
      if (m.id && m.id === get().media.artId) {
        const src = m.data
          ? `data:${m.mime || "image/jpeg"};base64,${m.data}`
          : typeof m.url === "string"
            ? m.url
            : null;
        set({ mediaArtUrl: src });
      }
      return;
    }

    if (msg.type === "media_lyrics") {
      useLyricsStore.getState().ingest(msg);
      return;
    }

    if (msg.type === "queue") {
      const m = msg as {
        rev?: number;
        index?: number;
        repeat?: "off" | "all" | "one";
        shuffle?: boolean;
        items?: QueueItem[];
      };
      const items = Array.isArray(m.items) ? m.items : [];
      set({
        queueRev: typeof m.rev === "number" ? m.rev : get().queueRev,
        queueIndex: typeof m.index === "number" ? m.index : -1,
        queueRepeat: m.repeat ?? "off",
        queueShuffle: Boolean(m.shuffle),
        queueCount: items.length,
        queueItems: items,
      });
      queueAddAnswered(items.length, true);
      return;
    }

    if ((msg.type as string) === "queue_result") {
      if ((msg as { ok?: boolean }).ok === false) queueAddAnswered(get().queueCount, false);
      return;
    }

    if (msg.type === "library") {
      const m = msg as Partial<LibraryInfo>;
      // A library_set_roots válasza a mappákkal együtt jön (infoJson(true)): ekkor igazolta a motor a mentést
      if (rootsSavePending && Array.isArray(m.roots)) {
        rootsSavePending = false;
        const lang = useAppStore.getState().lang;
        useSystemStore
          .getState()
          .showToast(translate(lang, "lib.saved", { name: translate(lang, "library.modalTitle") }), "ok");
      }
      set((prev) => ({
        libraryError: null,
        libraryInfo: {
          rev: typeof m.rev === "number" ? m.rev : prev.libraryInfo.rev,
          scanning: Boolean(m.scanning),
          scanned: typeof m.scanned === "number" ? m.scanned : 0,
          tracks: typeof m.tracks === "number" ? m.tracks : 0,
          albums: typeof m.albums === "number" ? m.albums : 0,
          folders: typeof m.folders === "number" ? m.folders : 0,
          videos: typeof m.videos === "number" ? m.videos : undefined,
          roots: Array.isArray(m.roots) ? m.roots : prev.libraryInfo.roots,
          errors: Array.isArray(m.errors) ? m.errors : [],
          errorCount: typeof m.errorCount === "number" ? m.errorCount : 0,
          skipped: typeof m.skipped === "number" ? m.skipped : 0,
        },
      }));
      return;
    }

    if (msg.type === "library_albums") {
      const m = msg as { offset?: number; total?: number; items?: AlbumSummary[] };
      const items = Array.isArray(m.items) ? m.items : [];
      const offset = typeof m.offset === "number" ? m.offset : 0;
      const total = typeof m.total === "number" ? m.total : items.length;
      if (albumsRefresh && offset === albumsRefresh.items.length) {
        const all = [...albumsRefresh.items, ...items];
        const missing = Math.min(albumsRefresh.want, total) - all.length;
        if (missing > 0 && items.length > 0) {
          albumsRefresh.items = all;
          sendEngineMessage({ type: "library_albums", offset: all.length, limit: Math.min(ALBUMS_MAX_LIMIT, missing) });
          return;
        }
        albumsRefresh = null;
        set({ albumsLoading: false, albumsTotal: total, albums: all });
        return;
      }
      set((prev) => ({
        albumsLoading: false,
        albumsTotal: total,
        // A lista végén túli lap (egy közben félbehagyott kérésé) lyukat hagyna: kimarad
        albums: offset === 0 ? items : offset > prev.albums.length ? prev.albums : [...prev.albums.slice(0, offset), ...items],
      }));
      return;
    }

    if (msg.type === "library_album") {
      const m = msg as unknown as AlbumDetail;
      set({
        currentAlbum: {
          id: m.id,
          title: m.title || "",
          artist: m.artist,
          various: m.various,
          year: m.year,
          art: m.art,
          duration: m.duration,
          tracks: Array.isArray(m.tracks) ? m.tracks : [],
        },
      });
      return;
    }

    if ((msg.type as string) === "library_films") {
      useFilmStore.getState().ingest(msg as object);
      return;
    }

    if (msg.type === "library_folder") {
      const m = msg as unknown as FolderDetail;
      set({
        currentFolder: {
          id: m.id ?? "",
          name: m.name || "",
          folders: Array.isArray(m.folders) ? m.folders : [],
          tracks: Array.isArray(m.tracks) ? m.tracks : [],
          videos: Array.isArray(m.videos) ? m.videos : undefined,
        },
      });
      return;
    }

    if (msg.type === "library_art") {
      const m = msg as { id?: string; data?: string; mime?: string };
      if (m.id) {
        artPending.delete(m.id);
        if (m.data) {
          const url = `data:${m.mime || "image/jpeg"};base64,${m.data}`;
          set((prev) => ({ artCache: { ...prev.artCache, [m.id!]: url } }));
        }
        pumpArtQueue();
      }
      return;
    }

    if (msg.type === "library_browse") {
      const m = msg as { path?: string; folders?: BrowseFolderEntry[] };
      set({
        browsePath: typeof m.path === "string" ? m.path : "",
        browseFolders: Array.isArray(m.folders) ? m.folders : [],
        browseLoading: false,
        browseError: null,
      });
      return;
    }

    if (msg.type === "library_error") {
      const m = msg as { error?: string; op?: string };
      if (m.op === "library_browse") {
        set({ browseLoading: false, browseError: m.error || "error" });
      } else if (!useFilmStore.getState().fail(m.error || "error")) {
        set({ libraryError: m.error || "error" });
        if (rootsSavePending) {
          rootsSavePending = false;
          const lang = useAppStore.getState().lang;
          const text =
            m.error === "remote"
              ? translate(lang, "target.remoteForbiddenToast")
              : translate(lang, "lib.error", { e: m.error || "?" });
          useSystemStore.getState().showToast(text, "warn", 5000);
        }
      }
      return;
    }

    if (msg.type === "radio_result") {
      // A motor csak a sikertelen rádióműveletre küldi (radio_bridge.hpp: fail); a régi felülethez hasonlóan jelezzük
      const m = msg as { ok?: boolean; error?: string };
      if (m.ok === false) {
        const lang = useAppStore.getState().lang;
        useSystemStore.getState().showToast(translate(lang, "lib.error", { e: radioErrorText(lang, m.error) }), "warn", 5000);
      }
      return;
    }

    if (msg.type === "playlists") {
      const m = msg as { rev?: number; items?: PlaylistSummary[] };
      set({
        playlistsRev: typeof m.rev === "number" ? m.rev : get().playlistsRev,
        playlists: Array.isArray(m.items) ? m.items : [],
      });
      return;
    }

    if ((msg.type as string) === "playlist_result") {
      const m = msg as unknown as { ok?: boolean; error?: string; id?: string; name?: string; undo?: PlaylistUndo };
      const pending = get().listAddPending;
      const lang = useAppStore.getState().lang;
      const { showToast } = useSystemStore.getState();
      if (pending) {
        set({ listAddPending: null });
        if (m.ok === false) showToast(translate(lang, m.error === "full" ? "lib.addFull" : "lib.addFailed", { name: pending.name }), "warn");
        else {
          const { id, undo } = m;
          // Új listánál a visszavonás csak kiürítené a listát, ezért ott nem kínáljuk
          const back = id && undo && pending.id !== null
            ? { label: translate(lang, "ui5.undo"), onClick: () => sendPlaylistUndo(id, undo.step, true) }
            : undefined;
          showToast(translate(lang, "lib.added", { name: m.name || pending.name }), "ok", back ? 8000 : undefined, back);
        }
      }
      const undoing = get().listUndoPending;
      set({ listUndoPending: false, listEditPending: null });
      if (m.ok === false) {
        set({ listRemovePending: null });
        // Közben más változtatott a listán: a motor semmihez nem nyúlt, a friss lista kell
        const open = get().currentPlaylist;
        if (undoing) showToast(translate(lang, "lib.undoFailed"), "warn");
        else if (m.error === "changed" && open && !pending) showToast(translate(lang, "lib.listChanged"), "warn");
        if ((undoing || m.error === "changed") && open) sendEngineMessage({ type: "playlist_get", id: open.id });
      }
      // A rövid válaszban nincsenek benne az elemek: a felsorolás és a megnyitott lista újra kell
      if (m.ok !== false) {
        sendEngineMessage({ type: "playlist_list" });
        if (m.id && get().currentPlaylist?.id === m.id) sendEngineMessage({ type: "playlist_get", id: m.id });
      }
      return;
    }

    if (msg.type === "playlist") {
      const m = msg as unknown as PlaylistDetail;
      const pending = get().listAddPending;
      if (pending && (pending.id === null ? !get().playlists.some((p) => p.id === m.id) : m.id === pending.id)) {
        set({ listAddPending: null });
        useSystemStore.getState().showToast(translate(useAppStore.getState().lang, "lib.added", { name: m.name || pending.name }), "ok");
        sendEngineMessage({ type: "playlist_list" });
        // Másik fülről adtak hozzá: a válasz ne nyissa meg a listát
        if (get().currentPlaylist?.id !== m.id) return;
      }
      set({
        currentPlaylist: {
          id: m.id,
          name: m.name || "",
          smart: Boolean(m.smart),
          rules: m.rules,
          items: Array.isArray(m.items) ? m.items : [],
          scanning: Boolean(m.scanning),
          rev: typeof m.rev === "number" ? m.rev : undefined,
          undo: m.undo,
        },
      });
      set({ listUndoPending: false });
      const edit = get().listEditPending;
      if (edit && edit.left > 1) set({ listEditPending: { ...edit, left: edit.left - 1 } });
      else if (edit) {
        set({ listEditPending: null });
        edit.done?.(get().currentPlaylist!.items);
      }
      const removed = get().listRemovePending;
      if (removed?.id === m.id) {
        set({ listRemovePending: null });
        const lang = useAppStore.getState().lang;
        const { undo } = m;
        const back = undo?.op === "remove"
          ? { label: translate(lang, "ui5.undo"), onClick: () => sendPlaylistUndo(m.id, undo.step) }
          : undefined;
        useSystemStore.getState().showToast(translate(lang, "lib.removedN", { n: removed.count }), "ok", back ? 8000 : undefined, back);
      }
      return;
    }

    if (msg.type === "radio") {
      const m = msg as { rev?: number; catalog?: boolean; items?: RadioStation[] };
      set({
        radioRev: typeof m.rev === "number" ? m.rev : get().radioRev,
        radioCatalog: Boolean(m.catalog),
        radioItems: Array.isArray(m.items) ? m.items : [],
      });
      return;
    }

    if (msg.type === "radio_search") {
      const m = msg as {
        req?: string;
        state?: string;
        error?: string;
        items?: RadioSearchHit[];
      };
      if (m.req?.startsWith(RADIO_BROWSE_REQ)) {
        useRadioBrowse.getState().ingest(m);
        return;
      }
      if (m.req !== undefined && (!m.req || m.req !== get().radioSearchReq)) return;
      if (m.state === "searching") {
        set({ radioSearching: true, radioSearchError: null });
        return;
      }
      clearRadioSearchTimer();
      set((s) => ({
        radioSearching: false,
        radioSearchError: m.error || null,
        radioSearchResults: Array.isArray(m.items) ? m.items : [],
        radioSearchedQ: s.radioSearchQ,
      }));
    }
  },

  // --- Lejátszó ---
  togglePlay: () => {
    const s = get();
    const md = s.media;
    if (!md.available) {
      if (s.queueCount > 0) {
        sendEngineMessage({ type: "queue_jump", index: s.queueIndex >= 0 ? s.queueIndex : 0 });
      }
      return;
    }
    const external = Boolean(md.app) && md.app !== "Aqulify";
    let action: "toggle" | "play" | "pause";
    if (external) {
      if (!(md.can.play || md.can.pause)) return;
      action = "toggle";
    } else {
      action = md.playing ? "pause" : "play";
      if (action === "play" && !md.can.play) return;
      if (action === "pause" && !md.can.pause) return;
    }
    sendEngineMessage({ type: "media", action });
    const nextPlaying = !md.playing;
    set({
      media: { ...md, playing: nextPlaying, positionAtMs: Date.now() },
      playHoldVal: nextPlaying,
      playHoldUntil: Date.now() + 700,
    });
  },

  mediaAction: (action) => {
    sendEngineMessage({ type: "media", action });
    if (action === "next" || action === "previous") set({ seekHold: null });
    const md = get().media;
    const external = Boolean(md.app) && md.app !== "Aqulify";
    if ((action === "next" || action === "previous") && external && md.playing) {
      resetSkipHold();
      const now = Date.now();
      const elapsed = md.live ? 0 : Math.max(0, (now - md.positionAtMs) / 1000);
      const pos = md.duration > 0 ? Math.min(md.duration, md.position + elapsed) : md.position + elapsed;
      set({ skipHoldUntil: now + SKIP_HOLD_MS, mediaSwitchPos: pos });
    }
  },

  seekTo: (positionSec) => {
    const md = get().media;
    const pos = Math.max(0, Math.min(md.duration || positionSec, positionSec));
    const now = Date.now();
    sendEngineMessage({ type: "media", action: "seek", position: pos });
    set({ media: { ...md, position: pos, positionAtMs: md.film ? now + SEEK_HOLD_MS : now }, seekHold: { key: mediaTrackKey(md), pos, at: now } });
  },

  setVolumeLevel: (level01) => {
    const lv = Math.max(0, Math.min(1, Number(level01.toFixed(3))));
    const prev = get();
    const msg: { type: "set_volume"; level: number; muted?: boolean } = {
      type: "set_volume",
      level: lv,
    };
    if (prev.volumeMuted && lv > 0) {
      msg.muted = false;
    }
    sendEngineMessage(msg);
    set({
      volumeLevel: lv,
      volumeMuted: msg.muted === false ? false : prev.volumeMuted,
      volHoldUntil: Date.now() + 1500,
    });
  },

  toggleMute: () => {
    const nextMuted = !get().volumeMuted;
    sendEngineMessage({ type: "set_volume", muted: nextMuted });
    set({ volumeMuted: nextMuted, volHoldUntil: Date.now() + 1500 });
  },

  setQueuePanelInSound: (open) => {
    set({ queuePanelInSound: open });
    if (open) {
      sendEngineMessage({ type: "queue_get" });
      sendEngineMessage({ type: "playlist_list" });
    }
  },

  // --- Sor ---
  requestQueue: () => {
    sendEngineMessage({ type: "queue_get" });
  },

  openMusicFile: (path) => {
    sendEngineMessage({ type: "player_open", path });
  },

  queueJump: (index) => {
    sendEngineMessage({ type: "queue_jump", index });
  },

  queueMove: (from, to) => {
    sendEngineMessage({ type: "queue_move", from, to });
  },

  queueRemove: (index) => {
    sendEngineMessage({ type: "queue_remove", index });
  },

  queueClear: () => {
    sendEngineMessage({ type: "queue_clear" });
  },

  cycleRepeat: () => {
    const cur = get().queueRepeat;
    const next = cur === "off" ? "all" : cur === "all" ? "one" : "off";
    set({ queueRepeat: next });
    sendEngineMessage({ type: "queue_repeat", mode: next });
  },

  toggleShuffle: () => {
    const next = !get().queueShuffle;
    set({ queueShuffle: next });
    sendEngineMessage({ type: "queue_shuffle", on: next });
  },

  queuePlaySource: (source, opts) => {
    sendEngineMessage({ type: "queue_shuffle", on: Boolean(opts.shuffle) });
    sendEngineMessage({
      type: "queue_play",
      source,
      ...(opts.id !== undefined ? { id: opts.id } : {}),
      ...(opts.ids !== undefined ? { ids: opts.ids } : {}),
      ...(opts.start !== undefined ? { start: opts.start } : {}),
    });
  },

  queueLoadPlaylist: (id) => {
    sendEngineMessage({ type: "queue_load", source: "playlist", id });
  },

  queueAddSource: (next, source, opts) => {
    sendEngineMessage({
      type: "queue_add",
      next,
      source,
      ...(opts.id !== undefined ? { id: opts.id } : {}),
      ...(opts.ids !== undefined ? { ids: opts.ids } : {}),
    });
  },

  // --- Zenetár ---
  setLibTab: (tab) => {
    set({ libTab: tab });
    if (tab === "albums") get().loadAlbums(0, false);
    else if (tab === "folders") get().openFolder("", "");
    else if (tab === "lists") sendEngineMessage({ type: "playlist_list" });
    else if (tab === "queue") sendEngineMessage({ type: "queue_get" });
    else if (tab === "radio") sendEngineMessage({ type: "radio_list" });
  },

  requestLibraryInfo: () => {
    sendEngineMessage({ type: "library_info" });
  },

  loadAlbums: (offset = 0, append = false) => {
    albumsRefresh = null;
    set({ albumsLoading: true, ...(append ? {} : { currentAlbum: null, albumsRev: get().libraryInfo.rev }) });
    sendEngineMessage({ type: "library_albums", offset, limit: ALBUMS_PAGE });
  },

  refreshAlbums: () => {
    const { albums, albumsLoading, albumsRev, libraryInfo } = get();
    // A bejárás alatt a motor listája még hiányos lehet; a végén úgyis új rev jön
    if (albumsLoading || libraryInfo.scanning || albumsRev === libraryInfo.rev) return;
    const want = Math.max(1, Math.ceil(albums.length / ALBUMS_PAGE)) * ALBUMS_PAGE;
    albumsRefresh = { want, items: [] };
    set({ albumsLoading: true, albumsRev: libraryInfo.rev });
    sendEngineMessage({ type: "library_albums", offset: 0, limit: Math.min(ALBUMS_MAX_LIMIT, want) });
  },

  markAlbumsStale: () => {
    albumsRefresh = null;
    set({ albumsLoading: false, albumsRev: -1 });
  },

  openAlbum: (id) => {
    sendEngineMessage({ type: "library_album", id });
  },

  closeAlbum: () => set({ currentAlbum: null }),

  openFolder: (id, name = "") => {
    if (!id) {
      set({ folderTrail: [] });
    } else {
      set((prev) => ({
        folderTrail: [...prev.folderTrail.filter((x) => x.id !== id), { id, name: name || id }],
      }));
    }
    askFolder(id);
  },

  goFolderUp: () => {
    const trail = get().folderTrail;
    if (trail.length <= 1) {
      set({ folderTrail: [] });
      askFolder("");
      return;
    }
    const nextTrail = trail.slice(0, -1);
    const parent = nextTrail[nextTrail.length - 1]!;
    set({ folderTrail: nextTrail });
    askFolder(parent.id);
  },

  refreshFolder: () => {
    const { currentFolder, folderTrail } = get();
    // lépés közben a régi mappa még a lapon van: a friss kérés a célmappáé
    if (currentFolder) askFolder(folderTrail[folderTrail.length - 1]?.id ?? "");
  },

  playFilms: (ids, shuffle = false) => {
    sendEngineMessage({ type: "queue_shuffle", on: shuffle });
    sendEngineMessage({ type: "queue_play", source: "videos", ids: ids.slice(0, MAX_FILMS_PLAY) });
  },

  requestArt: (id) => {
    if (!id || get().artCache[id] || artPending.has(id) || artQueue.includes(id)) return;
    artQueue.push(id);
    pumpArtQueue();
  },

  saveLibraryRoots: (roots) => {
    rootsSavePending = true;
    sendEngineMessage({ type: "library_set_roots", roots });
  },

  rescanLibrary: () => {
    sendEngineMessage({ type: "library_rescan" });
  },

  browseServerPath: (path) => {
    set({ browseLoading: true, browseError: null });
    sendEngineMessage({ type: "library_browse", path });
  },

  // --- Listák ---
  requestPlaylists: () => {
    sendEngineMessage({ type: "playlist_list" });
  },

  openPlaylist: (id) => {
    sendEngineMessage({ type: "playlist_get", id });
  },

  closePlaylist: () => set({ currentPlaylist: null }),

  createPlaylist: (opts) => {
    sendEngineMessage({
      type: "playlist_create",
      name: opts.name.trim(),
      ...(opts.source ? { source: opts.source } : {}),
      ...(opts.id ? { id: opts.id } : {}),
      ...(opts.ids ? { ids: opts.ids } : {}),
      ...(opts.rules ? { rules: opts.rules } : {}),
    });
    sendEngineMessage({ type: "playlist_list" });
  },

  updatePlaylist: (id, patch) => {
    sendEngineMessage({
      type: "playlist_update",
      id,
      ...(patch.name !== undefined ? { name: patch.name.trim() } : {}),
      ...(patch.rules !== undefined ? { rules: patch.rules } : {}),
    });
    sendEngineMessage({ type: "playlist_list" });
  },

  deletePlaylist: (id) => {
    sendEngineMessage({ type: "playlist_delete", id });
    set((prev) => ({
      currentPlaylist: prev.currentPlaylist?.id === id ? null : prev.currentPlaylist,
    }));
    sendEngineMessage({ type: "playlist_list" });
  },


  // --- Rádió ---
  requestRadioList: () => {
    sendEngineMessage({ type: "radio_list" });
  },

  playRadio: (id) => {
    sendEngineMessage({ type: "radio_play", id });
  },

  tryRadio: (name, url) => {
    sendEngineMessage({ type: "radio_try", name, url });
  },

  stopRadio: () => {
    sendEngineMessage({ type: "radio_stop" });
  },

  setRadioCatalog: (on) => {
    set({ radioCatalog: on });
    sendEngineMessage({ type: "radio_catalog", on });
  },

  searchRadio: (query) => {
    const q = query.trim();
    if (!q) return;
    const req = `rs-${radioSearchSeq++}`;
    clearRadioSearchTimer();
    // A korábbi találatok a válaszig láthatók maradnak: gépelés közben így nem villog a lista
    set({ radioSearchReq: req, radioSearchQ: q, radioSearching: true, radioSearchError: null });
    if (!sendEngineMessage({ type: "radio_search", q, req })) {
      set({ radioSearching: false, radioSearchError: "connect", radioSearchResults: [], radioSearchedQ: q });
      return;
    }
    radioSearchTimer = setTimeout(() => {
      radioSearchTimer = null;
      if (get().radioSearchReq !== req || !get().radioSearching) return;
      set({ radioSearchReq: "", radioSearching: false, radioSearchError: "timeout", radioSearchResults: [], radioSearchedQ: q });
    }, RADIO_SEARCH_TIMEOUT_MS);
  },

  clearRadioSearch: () => {
    clearRadioSearchTimer();
    // Az üres azonosító miatt egy még úton lévő válasz már nem hoz vissza találatokat
    set({ radioSearchReq: "", radioSearchQ: "", radioSearching: false, radioSearchError: null, radioSearchResults: [], radioSearchedQ: "" });
  },

  addRadioStation: (name, url) => {
    sendEngineMessage({ type: "radio_add", name: name.trim(), url: url.trim() });
  },

  updateRadioStation: (id, patch) => {
    sendEngineMessage({
      type: "radio_update",
      id,
      ...(patch.name !== undefined ? { name: patch.name.trim() } : {}),
      ...(patch.url !== undefined ? { url: patch.url.trim() } : {}),
    });
  },

  removeRadioStation: (id) => {
    sendEngineMessage({ type: "radio_remove", id });
  },

  moveRadioStation: (from, to) => {
    sendEngineMessage({ type: "radio_move", from, to });
  },
}));
