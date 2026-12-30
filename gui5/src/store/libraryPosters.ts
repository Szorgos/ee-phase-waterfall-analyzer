/**
 * A Zenetár filmjeinek kis képe, sok száz filmes mappában is:
 * - csak a most látszó kártyák képe készül; ami kigördült, kiesik a sorból;
 * - a natív rész egyszerre legfeljebb két kérést kap (zene közben egyet), így mindig a látszók következnek;
 * - amíg film megy, nem készül kép: a gyenge gépnek a lejátszásra kell az ereje. Kivétel a sorozat következő része, egyetlen kép.
 * A film helyét a motor mondja meg az ablaknak (`video_paths` -> `learn`), itt csak azonosítók vannak.
 */
import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { useVideoStore } from "@/store/videoStore";
import { nativeVideoCall } from "@/ws/nativeBridge";
import { sendEngineMessage } from "@/ws/session";

/** A kérések ennyi ideig gyűlnek, hogy egy görgetés ne filmenként kérdezzen. */
const WAIT_MS = 60;
/** A motor egy kérésben legfeljebb ennyi azonosítót fogad. */
const BATCH = 100;
/** Ha ennyi idő alatt nincs válasz a natív résztől, a sor továbblép. */
export const POSTER_TIMEOUT_MS = 20_000;

/** Ennyi után a válasz nélkül maradt útvonalkérés nem tartja fel a következőt. */
const PATHS_TIMEOUT_MS = 5_000;

const wanted = new Set<string>();
const learned = new Set<string>();
/** Az egyetlen úton lévő útvonalkérés azonosítói */
const asked = new Set<string>();
let askedTimer: ReturnType<typeof setTimeout> | undefined;
const running = new Map<string, ReturnType<typeof setTimeout>>();
let hosted = false;
/** Ennek a filmnek a képe film közben is elkészül (wantPosterNow). */
let urgent = "";
let timer: ReturnType<typeof setTimeout> | null = null;

const missing = (id: string) => !useVideoStore.getState().posters[id];

function askPaths(): void {
  timer = null;
  if (!hosted || asked.size > 0) return;   // útvonalat a motor csak a bejelentkezett ablaknak ad; a bejelentkezés után újra sorra kerül
  const ids = [...wanted].filter((id) => missing(id) && !learned.has(id)).slice(0, BATCH);
  if (ids.length === 0) return;
  for (const id of ids) asked.add(id);
  sendEngineMessage({ type: "video_paths", ids });
  askedTimer = setTimeout(() => { asked.clear(); pumpPosters(); }, PATHS_TIMEOUT_MS);
}

export function pumpPosters(): void {
  if (wanted.size === 0) return;
  timer ??= setTimeout(askPaths, WAIT_MS);
  const film = useVideoStore.getState().engine?.status ?? "idle";
  const busy = film !== "idle" && film !== "error";
  const limit = usePlayerStore.getState().media.playing ? 1 : 2;
  for (const id of wanted) {
    if (running.size >= limit) return;
    if ((busy && id !== urgent) || !learned.has(id) || running.has(id) || !missing(id)) continue;
    running.set(id, setTimeout(() => posterDone(id, false), POSTER_TIMEOUT_MS));
    void nativeVideoCall({ op: "poster", ids: [id] });
  }
}

/** Látszik-e a film kártyája. Ha újra látszóvá válik és közben nincs képe, újra sorra kerül. */
export function wantPoster(id: string, on: boolean): void {
  if (!on) { wanted.delete(id); return; }
  if (!missing(id) || typeof window.aqVideoNative !== "function" || useAppStore.getState().activeTargetId !== "local") return;
  wanted.add(id);
  pumpPosters();
}

/** Egy kép film közben: a „Következő rész” kártyáé. */
export function wantPosterNow(id: string): void {
  urgent = id;
  wantPoster(id, true);
}

/** A natív rész válaszolt (vagy túl sokáig nem): kép nélkül a film csak akkor próbálkozik újra, ha ismét látszóvá válik. */
export function posterDone(id: string, ok: boolean): void {
  clearTimeout(running.get(id));
  running.delete(id);
  wanted.delete(id);
  if (!ok) learned.delete(id);
  pumpPosters();
}

/** A motor válasza a `video_paths` kérésre. Az útvonal csak átmegy az ablakhoz. */
export function takePaths(items: Array<{ id: string; path: string }>): void {
  for (const id of asked) if (!items.some((x) => x.id === id)) wanted.delete(id);   // nem elérhető film: marad az ikon
  asked.clear();
  clearTimeout(askedTimer);
  if (items.length) {
    void nativeVideoCall({ op: "learn", paths: items.map((x) => x.path) }).then(() => {
      for (const x of items) learned.add(x.id);
      pumpPosters();
    });
  }
  pumpPosters();
}

export function postersHosted(on: boolean): void {
  hosted = on;
  if (on) pumpPosters();
  else asked.clear();   // a megszakadt kapcsolaton kért útvonalra már nem jön válasz
}
