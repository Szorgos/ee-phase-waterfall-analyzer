/**
 * Videó a sorból. A lejátszás állapota a motoré (`video_state`); a képet a natív ablak játssza (`aqVideoNative`,
 * src/video_window_linux.cpp), és ez a tároló köti össze a kettőt:
 * - csatlakozáskor bejelenti, hogy ez az ablak tud videót (`video_host`), ha tud;
 * - a `video_open` / `video_cmd` üzenetet a natív résznek adja, annak eseményeit a motornak (`video_event`);
 * - a teljes képernyő a lapé: a motornak a tényleges állapotot jelzi vissza (`view`).
 * A film útvonala csak átmegy ezen a kódon: a tárolóba és a naplóba nem kerül.
 */
import { create } from "zustand";
import { useAppStore } from "@/store/appStore";
import { posterDone, postersHosted, pumpPosters, takePaths } from "@/store/libraryPosters";
import { receiveFiles, type Opened } from "@/store/openedFiles";
import { useVideoPackageStore } from "@/store/videoPackageStore";
import { nativeVideoCall, onNativeVideoEvent, setWindowFullscreen } from "@/ws/nativeBridge";
import { useDspStore } from "@/store/dspStore";
import { translate } from "@/i18n";
import { type PlayerMediaSnapshot, type QueueItem, usePlayerStore } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";
import { type KeyAction, keyActionOf, setOptionalKeys } from "@/store/keysStore";
import type { ClientMessage, ServerMessage, VideoScreen, VideoStateMessage, VideoTrack } from "@/ws/protocol";
import { sendEngineMessage } from "@/ws/session";

/** Ami csak ebben az ablakban tudható: a natív rész méri, a motor állapotában nincs benne. */
export interface VideoLive {
  /** A kép és a hang eltérése (ms, az utolsó mérések közepe); null: még nincs elég mérés */
  avsyncMs: number | null;
  dropped: number;
  frame: number;
  /** Mire vár a kép fél másodpercnél tovább: a hosszú hangláncra vagy az adatra */
  wait: "" | "audio" | "cache";
  /** A gép nem bírja: az utolsó öt másodpercben sok kép maradt ki, vagy a kép tartósan lemaradt a hangtól */
  slow: boolean;
}

/** A legutóbb megnyitott filmek (a motor `video_list` válasza), útvonal nélkül */
export interface SubLine {
  t: number;
  text: string;
  text2?: string;
}
/** Ezeket a lap írja ki; a többit (formázott, képes) az ablak rajzolja (video_film.cpp, webSubs) */
const PLAIN_SUBS = new Set(["subrip", "webvtt", "mov_text", "text"]);
const PICTURE_SUBS = new Set(["hdmv_pgs_subtitle", "dvd_subtitle", "dvb_subtitle", "xsub"]);
export const isPictureSub = (x: VideoTrack): boolean => PICTURE_SUBS.has(x.codec ?? "");
export const isStyledSub = (x: VideoTrack | undefined): boolean => Boolean(x?.codec) && !PLAIN_SUBS.has(x!.codec!);
export const sid2Of = (e: VideoStateMessage | null): number => (typeof e?.settings?.sid2 === "number" ? e.settings.sid2 : -1);

export interface VideoMark {
  n: number;
  t: number;
  title: string;
}

export interface KnownVideo {
  id: string;
  title: string;
  duration: number;
  position: number;
  available: boolean;
}

/** Ennyi kép marad a memóriában (egy kép 5–15 KB). */
const MAX_IMAGES = 200;
function remember(map: Record<string, string>, key: string, src: string): Record<string, string> {
  const keys = Object.keys(map);
  const next = keys.length >= MAX_IMAGES ? Object.fromEntries(Object.entries(map).slice(keys.length - MAX_IMAGES + 1)) : { ...map };
  next[key] = src;
  return next;
}
/** Az idővonal képeinek rácsa: legfeljebb 200 különböző hely egy filmben, de másodpercnél nem sűrűbben. */
export function previewKey(t: number, duration: number): string {
  const step = Math.max(1, duration / 200);
  return (Math.floor(t / step) * step).toFixed(1);
}
const askedPosters = new Set<string>();

/** A megjegyzett válasz arra, hol menjen a film. A kijelzőt a neve és a mérete azonosítja, mert a sorszáma változhat. */
export const STORAGE_VIDEO_SCREEN = "aqulify_video_screen";
type SavedScreen = "window" | { name: string; width: number; height: number };
function savedScreen(): SavedScreen | null {
  try {
    const v: unknown = JSON.parse(localStorage.getItem(STORAGE_VIDEO_SCREEN) ?? "null");
    if (v === "window") return v;
    const o = v as { name?: unknown; width?: unknown; height?: unknown } | null;
    return o && typeof o.name === "string" && typeof o.width === "number" && typeof o.height === "number" ? { name: o.name, width: o.width, height: o.height } : null;
  } catch {
    return null;
  }
}
/** Ebben a menetben (a sor leállásáig) már eldőlt, hol megy a film: a sor következő filmjénél nem kérdezünk újra. */
let screenDecided = false;
export type VideoToast = "pictures" | "home" | "snapshotFailed" | "subFileFailed" | "marked" | "audioFailed";

const NO_LIVE: VideoLive = { avsyncMs: null, dropped: 0, frame: 0, wait: "", slow: false };
/** Ekkora eltérésig mondjuk azt, hogy a kép és a hang együtt van. */
export const AV_TOGETHER_MS = 40;
const AV_SAMPLES = 4;
let avSamples: number[] = [];
/** Ennyi jelentés (negyed másodpercenként egy) alapján dől el, hogy a gép bírja-e a filmet. */
const SLOW_SAMPLES = 20;
/** Öt másodperc alatt ennyi eldobott kép, illetve ennyi tartós lemaradás (ms) már látszik. */
const SLOW_DROPS = 15, SLOW_MS = 250;
let slowSamples: Array<{ dropped: number; ms: number }> = [];

export interface VideoState {
  /** null: a motor nem tud videót (más rendszer, régi motor), vagy még nem jelentkezett */
  engine: VideoStateMessage | null;
  /** Az ebben az ablakban futó tétel jele (0: nincs) */
  hereToken: number;
  /** Az itt legutóbb leállt tétel: amíg a motor új állapota megjön, nem „másik ablakban megy” */
  stoppedToken: number;
  /** A lap által rajzolt feliratszöveg (a formázott és a képes feliratot a natív rész rajzolja) */
  subtitle: string;
  /** A második felirat most látszó szövege */
  subtitle2: string;
  /** A teljes felirat olvasáshoz; külön szakaszokban érkezik, a hely körül kezdve. `of`: melyik filmé és sávoké; `read`: ennyi mp van meg */
  text: { of: string; read: number; list: SubLine[]; done: boolean; picture: boolean; stalled: boolean } | null;
  /** Nyitva van-e a videó teljes képernyős rétege */
  fullscreen: boolean;
  /** Az utolsó `queue_result` hibája egy megnyitási kísérletnél ("" = nincs) */
  openError: string;
  live: VideoLive;
  /** slowDecoder: a rendszerben csak a szűkített, egy magot használó H.264-dekóder van */
  file: { container: string; bytes: number; slowDecoder: boolean };
  /** Rövid visszajelzés a kép sarkában; az id minden újnál nő */
  toast: { kind: VideoToast; id: number } | null;
  /** Az utolsó pillanatkép kicsiben; copied: már a vágólapon van */
  shot: { src: string; copied: boolean };
  previews: Record<string, string>;
  posters: Record<string, string>;
  recent: KnownVideo[];
  /** Megnyitható fájlt (filmet vagy zenét) húznak az ablak fölött */
  dragVideo: boolean;
  /** Az ablak a behúzott zenét is átadja */
  audioDrop: boolean;
  screens: VideoScreen[];
  /** Melyik rendszer útmutatója mutatható hiányzó dekódernél ("" = egyiké sem) */
  codecGuide: "" | "fedora";
  /** Hol megy most a kép: "" = az ablakban; live: van-e közben élő kis kép az ablakban */
  screen: { id: string; name: string; live: boolean };
  askScreen: { token: number; change: boolean } | null;
  /** Annak a kijelzőnek a neve, amelyik film közben eltűnt ("" = nincs); névtelennél "#" és a sorszáma */
  lostScreen: string;
  /** A feliratsorok a hely körül („Igazítás hallás után”); null: még készül */
  lines: { from: number; to: number; list: Array<{ t: number; text: string }> } | null;
  /** Az Előtte / Utána vonal; null: nincs. A film a vonalhoz megáll: `wait` amíg áll meg, `ask` amíg az ablak elkészíti a két képet */
  compare: { state: "wait" | "ask" | "on"; x: number; resume: boolean } | null;
  /** A megnyitott film saját jelölései, idő szerint; null: a motor még nem küldte (vagy nem tudja) */
  marks: { id: string; items: VideoMark[] } | null;

  ingestServerMessage: (msg: ServerMessage) => void;
  /** Kapcsolat a motorral: bejelentkezés gazdaként; megszakadáskor a motor állapota ismeretlen */
  onConnected: () => void;
  onDisconnected: () => void;
  setFullscreen: (on: boolean) => void;
  /** Beállítás kérése a motortól; a felület a motor visszajelzett állapotát mutatja */
  set: (key: string, value: number | string | boolean) => void;
  openSubtitleFile: () => void;
  openFiles: (paths: string[]) => void;
  /** Már ismert film indítása az azonosítójával (onnan, ahol abbamaradt) */
  playKnown: (id: string) => void;
  askPreview: (t: number, duration: number) => void;
  askPoster: (id: string) => void;
  copySnapshot: () => void;
  dropFiles: () => void;
  openUrl: (url: string) => void;
  answerScreen: (id: string, remember: boolean) => void;
  changeScreen: () => void;
  /** A kijelzők újraolvasása (melyiken van most az ablak) */
  refreshScreens: () => void;
  askLines: () => void;
  addMark: () => void;
  renameMark: (n: number, title: string) => void;
  removeMark: (n: number) => void;
  /** A teljes felirat kérése olvasáshoz; ha már megvan vagy úton van, nem kéri újra */
  /** again: a megszakadt olvasás újrakezdése, a már megjött sorok megtartásával */
  askText: (again?: boolean) => void;
  toggleSub2: () => void;
  openAudioFile: () => void;
  clearAudioFile: () => void;
  startCompare: () => void;
  moveCompare: (x: number) => void;
  /** A vonal vége; ha a film miatta állt meg, folytatódik */
  stopCompare: () => void;
}

/** Az ablak tényleges teljes képernyős állapota (a natív rész jelzi). */
let windowFullscreen = false;
let lastView = "";

function reportView(): void {
  const { hereToken, fullscreen, screen } = useVideoStore.getState();
  if (!hereToken) return;
  const on = fullscreen && windowFullscreen;
  const key = `${hereToken}|${on}|${screen.id}`;
  if (key === lastView) return;
  lastView = key;
  sendEngineMessage({ type: "video_event", token: hereToken, event: "view", fullscreen: on, screen: screen.id });
}

export const useVideoStore = create<VideoState>((set, get) => ({
  engine: null,
  hereToken: 0,
  stoppedToken: 0,
  subtitle: "",
  subtitle2: "",
  text: null,
  fullscreen: false,
  openError: "",
  live: NO_LIVE,
  file: { container: "", bytes: 0, slowDecoder: false },
  toast: null,
  shot: { src: "", copied: false },
  previews: {},
  posters: {},
  recent: [],
  dragVideo: false,
  audioDrop: false,
  screens: [],
  codecGuide: "",
  screen: { id: "", name: "", live: false },
  askScreen: null,
  lostScreen: "",
  lines: null,
  compare: null,
  marks: null,

  ingestServerMessage: (msg) => {
    switch (msg.type) {
      case "video_state": {
        const st = msg as VideoStateMessage;
        // a félbehagyott filmek listája indulás és leállás után változik
        if (get().engine?.token !== st.token || (get().engine?.status === "idle") !== (st.status === "idle")) sendEngineMessage({ type: "video_list" });
        set({ engine: st, ...(st.status !== "idle" ? { openError: "" } : {}) });
        if (st.status === "idle") screenDecided = false;
        syncKeys();
        askMarks();
        followCompare(st);
        if (miniOn(st)) {   // a kép nem itt van: ami a képre épül, bezárul
          get().stopCompare();
          if (get().fullscreen) get().setFullscreen(false);
        }
        syncMini();
        pumpPosters();   // film végén a félretett kis képek folytatódnak
        if (get().askScreen && (st.status === "idle" || st.status === "error")) set({ askScreen: null });
        if (st.status === "idle" && get().fullscreen) get().setFullscreen(false);
        return;
      }
      case "state":   // a képességek itt érkeznek
        syncKeys();
        askMarks();
        return;
      case "marks": {
        const m = msg as { id?: unknown; items?: unknown };
        if (typeof m.id !== "string" || m.id !== playingId() || !Array.isArray(m.items)) return;
        const say = (key: string, kind: "ok" | "error") => useSystemStore.getState().showToast(translate(useAppStore.getState().lang, key), kind, 3000);
        if ((msg as { error?: unknown }).error && markAsked) { markAsked = false; say("np.markFailed", "error"); }
        const items = (m.items as Array<Partial<VideoMark>>)
          .filter((x): x is VideoMark => typeof x.n === "number" && typeof x.t === "number" && Number.isFinite(x.t))
          .map((x) => ({ n: x.n, t: x.t, title: typeof x.title === "string" ? x.title : "" }))
          .sort((a, b) => a.t - b.t);
        const more = markAsked && items.length > (get().marks?.items.length ?? 0);
        if (more) markAsked = false;
        // a film lapján a visszajelzés a kép sarkában van, máshol értesítés
        const corner = useAppStore.getState().activeView === "cover" && videoVisible(get().engine, usePlayerStore.getState().media.available);
        if (more && !corner) say("video.marked", "ok");
        set((s) => ({ marks: { id: m.id as string, items }, ...(more && corner ? { toast: { kind: "marked" as const, id: (s.toast?.id ?? 0) + 1 }, shot: { src: "", copied: false } } : {}) }));
        return;
      }
      case "video_list": {
        const items = (msg as { items?: KnownVideo[] }).items;
        set({ recent: Array.isArray(items) ? items : [] });
        return;
      }
      case "video_open": {
        const m = msg as { token?: number };
        if (typeof m.token !== "number") return;
        avSamples = [];
        slowSamples = [];
        set({ hereToken: m.token, subtitle: "", subtitle2: "", text: null, openError: "", live: NO_LIVE, file: { container: "", bytes: 0, slowDecoder: false }, toast: null, previews: {}, compare: null });
        lastView = "";
        const req = msg as unknown as Record<string, unknown>;
        const { screens } = get();
        const saved = savedScreen();
        const target = saved && saved !== "window" ? screens.find((s) => s.name === saved.name && s.width === saved.width && s.height === saved.height) : undefined;
        const ask = screens.length > 1 && !req.screen && !screenDecided && saved !== "window" && !target;
        set({ askScreen: ask ? { token: m.token, change: false } : null, lostScreen: "", lines: null });
        void nativeVideoCall({ op: "open", ...req, ...(ask ? { paused: true } : {}) });
        if (!ask && target && !req.screen && !screenDecided) {
          screenDecided = true;
          get().set("screen", target.id);
        }
        // A kép a Most szól nézetben van
        useAppStore.getState().setActiveView("cover");
        return;
      }
      case "video_cmd": {
        const m = msg as { token?: number; action?: string; key?: string; value?: unknown };
        if (m.action === "set" && m.key === "fullscreen") {
          if (m.token === get().hereToken) get().setFullscreen(m.value === true);
          return;
        }
        // a kérdés közben máshonnan (telefon, lejátszógomb) indították: a film az ablakban megy tovább
        if (m.action === "play" && get().askScreen?.change === false) { screenDecided = true; set({ askScreen: null }); }
        void nativeVideoCall({ op: "cmd", ...(msg as unknown as Record<string, unknown>) });
        return;
      }
      case "video_paths": {   // az útvonal csak átmegy az ablakhoz: sem a tárolóba, sem a naplóba nem kerül
        const got = ((msg as { items?: Array<{ id?: unknown; path?: unknown }> }).items ?? []).filter((x): x is { id: string; path: string } => typeof x.id === "string" && typeof x.path === "string");
        takePaths(got);
        return;
      }
      case "queue_result": {
        const m = msg as { ok?: boolean; error?: string };
        if (m.ok === false && ["not_video", "file", "no_host", "no_player", "no_video", "bad_url", "crossover", "measuring"].includes(m.error ?? "")) {
          set({ openError: m.error ?? "" });
          // az ok a Most szól nézetben olvasható: a sikertelen megnyitás is oda visz, ahová a sikeres (a cím hibája a saját ablakában látszik)
          if (m.error !== "bad_url") {
            useAppStore.getState().setActiveView("cover");
            useAppStore.getState().setInspectorOpen(true);   // az ok a sor panelján van, és a megnyitás bármelyik lapról jöhet
          }
        }
        return;
      }
    }
  },

  onConnected: () => {
    void nativeVideoCall({ op: "init" }).then((info) => {
      if (!info) return;   // böngésző vagy videó nélküli ablak
      const { hereToken } = get();
      const { codecGuide, audioDrop, ...host } = info;
      set({ screens: info.screens, codecGuide: codecGuide ?? "", audioDrop: audioDrop === true });
      sendEngineMessage({ type: "video_host", ...host, ...(hereToken ? { token: hereToken } : {}) });
      postersHosted(true);
    });
  },
  onDisconnected: () => {
    lastMini = "";
    marksFor = "";
    postersHosted(false);
    set({ engine: null });
  },

  setFullscreen: (on) => {
    if (on === get().fullscreen || (on && (!get().hereToken || get().screen.id || miniOn(get().engine)))) return;   // másik kijelzőn már az egészet kitölti
    set({ fullscreen: on });
    if (!on) setWindowFullscreen(false);
    reportView();
  },

  set: (key, value) => sendEngineMessage({ type: "video_set", key, value }),
  openSubtitleFile: () => void nativeVideoCall({ op: "subfile" }),

  openFiles: (paths) => {
    if (paths.length === 0) return;
    lastAsk = () => get().openFiles(paths);
    set({ openError: "" });
    void nativeVideoCall({ op: "learn", paths });   // hogy a sorban lévő, még nem játszott filmnek is legyen képe
    sendEngineMessage({ type: "queue_play", source: "files", paths });
  },
  playKnown: (id) => sendEngineMessage({ type: "queue_play", source: "videos", ids: [id] }),
  askPreview: (t, duration) => {
    const key = previewKey(t, duration);
    if (get().previews[key] === undefined) void nativeVideoCall({ op: "preview", t: Number(key) });
  },
  askPoster: (id) => {
    if (get().posters[id] || askedPosters.has(id)) return;
    askedPosters.add(id);
    void nativeVideoCall({ op: "poster", ids: [id] });
  },
  copySnapshot: () => void nativeVideoCall({ op: "copy" }),
  dropFiles: () => {
    set({ dragVideo: false });
    void nativeVideoCall({ op: "drop" });
  },
  openUrl: (url) => {
    lastAsk = () => get().openUrl(url);
    set({ openError: "" });
    sendEngineMessage({ type: "queue_play", source: "url", url });
  },
  answerScreen: (id, remember) => {
    const { askScreen, screens, engine } = get();
    if (!askScreen) return;
    set({ askScreen: null });
    screenDecided = true;
    if (remember) {
      const s = screens.find((x) => x.id === id);
      try {
        localStorage.setItem(STORAGE_VIDEO_SCREEN, JSON.stringify(s ? { name: s.name, width: s.width, height: s.height } : "window"));
      } catch {
        // privát mód: csak erre a menetre szól
      }
    }
    if (id !== get().screen.id) get().set("screen", id);
    // a kérdés alatt a film állt; ha közben szándékosan szüneteltették, úgy is marad
    if (!askScreen.change && engine?.status !== "paused") void nativeVideoCall({ op: "cmd", token: askScreen.token, action: "play" });
  },
  changeScreen: () => {
    const token = get().hereToken;
    if (token) set({ askScreen: { token, change: true } });
  },
  refreshScreens: () => void nativeVideoCall({ op: "init" }).then((info) => { if (info?.screens.length) set({ screens: info.screens }); }),
  askLines: () => {
    set({ lines: null });
    void nativeVideoCall({ op: "lines" });
  },
  addMark: () => {
    const id = playingId();
    if (!id || !hasCap("marks")) return;
    markAsked = true;
    sendEngineMessage({ type: "mark_add", id, t: Math.round(filmPos() * 10) / 10, title: "" });
  },
  renameMark: (n, title) => {
    const id = playingId();
    if (id) sendEngineMessage({ type: "mark_rename", id, n, title: title.trim().slice(0, 80) });
  },
  removeMark: (n) => {
    const id = playingId();
    if (id) sendEngineMessage({ type: "mark_remove", id, n });
  },
  askText: (again = false) => {
    const { engine, text } = get();
    const of = textOf(engine), same = text?.of === of;
    if (!of || (same && !again)) return;
    set({ text: { of, read: 0, list: same ? text!.list : [], done: false, picture: false, stalled: false } });
    watchText();
    void nativeVideoCall({ op: "lines", all: true });
  },
  toggleSub2: () => {
    const { engine } = get();
    if ((engine?.sid ?? 0) <= 0) return;
    const on = sid2Of(engine);
    if (on > 0) lastSid2 = on;
    const can = tracksOf(engine, "sub").filter((x) => x.id !== engine!.sid && !isPictureSub(x));
    const next = can.find((x) => x.id === lastSid2) ?? can[0];
    if (on > 0) get().set("sid2", -1);
    else if (next) get().set("sid2", next.id);
  },
  openAudioFile: () => void nativeVideoCall({ op: "audiofile" }),
  clearAudioFile: () => void nativeVideoCall({ op: "audiofile", clear: true }),
  startCompare: () => {
    const { engine, compare, hereToken } = get();
    if (compare || miniOn(engine) || !hereToken || engine?.token !== hereToken || !engine.features?.includes("compare")) return;
    const playing = engine.status === "playing";
    set({ compare: { state: playing ? "wait" : "ask", x: COMPARE_START, resume: playing } });
    if (playing) sendEngineMessage({ type: "media", action: "pause" });
    else void nativeVideoCall({ op: "compare", on: true, x: COMPARE_START });
  },
  moveCompare: (x) => {
    const { compare } = get();
    if (compare?.state !== "on") return;
    const to = Math.min(1, Math.max(0, x));
    set({ compare: { ...compare, x: to } });
    void nativeVideoCall({ op: "compare", on: true, x: to });
  },
  stopCompare: () => {
    const { compare } = get();
    if (!compare) return;
    set({ compare: null });
    if (compare.state !== "wait") void nativeVideoCall({ op: "compare", on: false });
    if (compare.resume) sendEngineMessage({ type: "media", action: "play" });
  },
}));

/** Nyomva tartva ismétlődő műveletek */
const HELD: ReadonlySet<KeyAction> = new Set<KeyAction>(["seekBack", "seekForward", "volumeUp", "volumeDown", "framePrev", "frameNext"]);

/**
 * A film billentyűi (átírhatók, keysStore): ugrás 5 mp-et, hangerő, felirat, némítás, pillanatkép, szünetben képkockánkénti
 * léptetés… Nyitott párbeszédnél nem élnek. A `page` két művelete a film lapjához kötött, máshol nincs mit nyitniuk.
 * Igaz, ha a leütés a filmé, akkor is, ha épp nem tehet semmit.
 */
export function videoKey(e: KeyboardEvent, page?: { compare: () => void; read: () => void }): boolean {
  if (document.querySelector(':is([role="dialog"]:not(.aq-vid-fs), [role="alertdialog"]):not([data-closed])')) return false;
  const { engine, set, compare } = useVideoStore.getState();
  const p = usePlayerStore.getState();
  const paused = engine?.status === "paused" && !compare;
  const can = (f: string) => engine?.features?.includes(f) === true;
  const act: Partial<Record<KeyAction, () => void>> = {
    seekBack: () => p.seekTo(filmPos() - 5),
    seekForward: () => p.seekTo(filmPos() + 5),
    volumeUp: p.volumeAvailable ? () => p.setVolumeLevel(p.volumeLevel + 0.05) : undefined,
    volumeDown: p.volumeAvailable ? () => p.setVolumeLevel(p.volumeLevel - 0.05) : undefined,
    subtitles: tracksOf(engine, "sub").length ? () => set("sid", (engine?.sid ?? 0) > 0 ? -1 : 0) : undefined,
    mute: p.volumeAvailable ? () => p.toggleMute() : undefined,
    snapshot: () => set("snapshot", true),
    framePrev: paused ? () => set("step", -1) : undefined,
    frameNext: paused ? () => set("step", 1) : undefined,
    sub2: can("sub2") ? () => useVideoStore.getState().toggleSub2() : undefined,
    read: can("substext") && (engine?.sid ?? 0) > 0 ? page?.read : undefined,
    mark: hasCap("marks") && engine?.id ? () => useVideoStore.getState().addMark() : undefined,
    loop: loopFits(useDspStore.getState().caps, engine) ? stepLoop : undefined,
    night: can("night") ? () => set("night", engine?.prefs?.night !== true) : undefined,
    compare: can("compare") ? page?.compare : undefined,
    mini: can("mini") ? () => set("mini", !miniOn(engine)) : undefined,
  };
  const action = keyActionOf(e, true);
  if (!action || !(action in act)) return false;
  const f = act[action];
  if (!f || (e.repeat && !HELD.has(action))) return true;
  e.preventDefault();
  f();
  return true;
}

/** A film lapja él-e: akkor a billentyűit ő figyeli (VideoStage). */
let pageKeys = false;
export const setPageKeys = (on: boolean): void => { pageKeys = on; };

/**
 * A film saját ablakában (kisablak, másik kijelző) leütött billentyű: a lap úgy kapja meg, mintha a főablakban nyomták volna
 * meg. Kisablaknál a film billentyűi más nézetben is élnek; ezeket a nézet nem kapja meg, így egy leütés csak egyszer fut le.
 */
function takeKey(ev: Record<string, unknown>): void {
  const key = typeof ev.key === "string" ? ev.key : "";
  // AltGr: Windowson Ctrl+Altként is érkezhet, de csak a karakterhez kell (például magyar kiosztásnál az & és a @)
  const altGr = ev.ctrl === true && ev.alt === true && key.length === 1;
  const e = new KeyboardEvent("keydown", {
    key, code: key === " " ? "Space" : "", ctrlKey: ev.ctrl === true && !altGr, altKey: ev.alt === true && !altGr, shiftKey: ev.shift === true, repeat: ev.repeat === true, bubbles: true, cancelable: true,
  });
  const { engine, hereToken } = useVideoStore.getState();
  const film = hereToken !== 0 && hereToken === engine?.token && ["playing", "paused", "ended"].includes(engine.status);
  if (!pageKeys && film && miniOn(engine) && videoKey(e)) return;
  window.dispatchEvent(e);
}

/** A film a kisablakban megy-e (a tényleges állás) */
export const miniOn = (e: VideoStateMessage | null): boolean => e?.mini === true && e.features?.includes("mini") === true;
/** A kisablak gombjait az ablak rajzolja: a némítás, a téma színe és a feliratok innen jutnak hozzá, ha valamelyik változott. */
let lastMini = "";
function syncMini(): void {
  if (!useVideoStore.getState().engine?.features?.includes("mini")) return;
  const css = getComputedStyle(document.documentElement);
  const hex = (name: string) => { const v = css.getPropertyValue(name).trim().toUpperCase(); return /^#[0-9A-F]{6}$/.test(v) ? v : ""; };
  const lum = (c: string) => [1, 3, 5].reduce((s, i, k) => s + (parseInt(c.slice(i, i + 2), 16) / 255) ** 2.2 * [0.2126, 0.7152, 0.0722][k]!, 0);
  const accent = hex("--prog-fill"), dark = hex("--grad-on-ink");
  // világos színen sötét, sötéten fehér jel: amelyik jobban elválik
  const ink = accent && dark && (lum(accent) + 0.05) / (lum(dark) + 0.05) > 1.05 / (lum(accent) + 0.05) ? dark : "#FFFFFF";
  const say = (key: string) => translate(useAppStore.getState().lang, key);
  const req = {
    op: "mini", muted: usePlayerStore.getState().volumeMuted, ...(accent && { accent, accentInk: ink }),
    labels: { sound: say("video.d.sound"), play: say("np.play"), pause: say("np.pause"), back: say("video.miniBack") },
  };
  const key = JSON.stringify(req);
  if (key === lastMini) return;
  lastMini = key;
  void nativeVideoCall(req);
}

export const hasCap = (cap: string): boolean => useDspStore.getState().caps.includes(cap);
/** Ezeknek a képességeknek saját billentyűjük van (a két név ugyanaz) */
const FEATURE_KEYS = ["mini", "compare", "night", "sub2"] as const;
/** A legutóbb használt második felirat: a billentyű ezt kapcsolja vissza */
let lastSid2 = 0;
const textOf = (e: VideoStateMessage | null): string => (e && (e.sid ?? 0) > 0 ? `${e.token}|${e.sid}|${sid2Of(e)}` : "");
/** Legfeljebb ennyi feliratsort tart meg az olvasó (animált feliratok elleni védelem). */
export const MAX_TEXT_LINES = 20_000;
/** Ennyi idő után számít megszakadtnak az olvasás, ha nem jön új darab */
export const TEXT_STALL_MS = 20_000;
let textTimer: ReturnType<typeof setTimeout> | undefined;
function watchText(): void {
  clearTimeout(textTimer);
  textTimer = setTimeout(() => {
    const { text } = useVideoStore.getState();
    if (text && !text.done) useVideoStore.setState({ text: { ...text, stalled: true } });
  }, TEXT_STALL_MS);
}
/** Az érkező darab hozzáfűzése; ugyanaz a sor többször is jöhet. */
function addText(ev: Record<string, unknown>): void {
  const { text, engine } = useVideoStore.getState();
  if (!text || text.of !== textOf(engine)) return;
  const got = (Array.isArray(ev.lines) ? ev.lines : []) as SubLine[];
  const valid: SubLine[] = [];
  let prevT = -Infinity;
  let ordered = true;
  for (const l of got) {
    if (typeof l.t !== "number" || typeof l.text !== "string") continue;
    if (l.t < prevT) ordered = false;
    prevT = l.t;
    valid.push(l);
  }
  let list = text.list;
  let capped = list.length >= MAX_TEXT_LINES;
  if (valid.length > 0 && !capped) {
    const lastT = list.length > 0 ? list[list.length - 1]!.t : -Infinity;
    if (ordered && valid[0]!.t > lastT) {
      // A darab időben a végére illik: nem másoljuk és nem rendezzük újra a meglévő listát
      const seen = new Set<string>();
      for (const l of valid) {
        const k = `${l.t}|${l.text}`;
        if (seen.has(k)) continue;
        seen.add(k);
        list.push(l);
        if (list.length >= MAX_TEXT_LINES) { capped = true; break; }
      }
    } else {
      const map = new Map(list.map((l) => [`${l.t}|${l.text}`, l]));
      for (const l of valid) {
        const k = `${l.t}|${l.text}`;
        if (!map.has(k) && map.size >= MAX_TEXT_LINES) { capped = true; break; }
        map.set(k, l);
      }
      if (map.size >= MAX_TEXT_LINES) capped = true;
      list = [...map.values()].sort((a, b) => a.t - b.t);
    }
  }
  const done = ev.done === true || capped;
  useVideoStore.setState({
    text: {
      of: text.of, list, done, picture: ev.picture === true, stalled: false,
      read: text.read + Math.max(0, num(ev.to) - num(ev.from)),
    },
  });
  if (done) clearTimeout(textTimer);
  else watchText();
}
function syncKeys(): void {
  const { engine } = useVideoStore.getState();
  setOptionalKeys([...FEATURE_KEYS.filter((k) => engine?.features?.includes(k)), ...(hasCap("marks") ? (["mark"] as const) : []), ...(hasCap("loop") ? (["loop"] as const) : []), ...(engine?.features?.includes("substext") ? (["read"] as const) : [])]);
}

/** A saját „Jelölés ide” kérésünkre várunk választ (a visszajelzés csak ennek szól) */
let markAsked = false;
let marksFor = "";
/** Mi szól a saját lejátszónkból: film, szám vagy rádió; más program hangjánál és csendben null. Az `id` a jelölésekhez kell, üres lehet. */
export interface NowPlaying {
  kind: "video" | "music" | "radio";
  id: string;
  duration: number;
}
export function whatPlays(engine: VideoStateMessage | null, media: PlayerMediaSnapshot, item: QueueItem | undefined): NowPlaying | null {
  if (isFilm(engine)) return { kind: "video", id: engine!.id ?? "", duration: engine!.duration ?? 0 };
  if (!media.available || (media.app && media.app !== "Aqulify")) return null;
  if (media.live) return { kind: "radio", id: "", duration: 0 };
  return { kind: "music", id: item && item.kind !== "video" ? item.id : "", duration: media.duration };
}
function playingId(): string {
  const p = usePlayerStore.getState();
  return whatPlays(useVideoStore.getState().engine, p.media, p.queueIndex >= 0 ? p.queueItems[p.queueIndex] : undefined)?.id ?? "";
}
/** A most szóló film vagy szám jelöléseinek kérése, ha még nem kértük (film: állapotváltáskor, zene: PlayExtras) */
export function askMarks(): void {
  const id = hasCap("marks") ? playingId() : "";
  if (id === marksFor) return;
  marksFor = id;
  markAsked = false;
  useVideoStore.setState({ marks: null });
  if (id) sendEngineMessage({ type: "marks_get", id });
}

/** A film helye most (s), a lejátszósávéval azonos becsléssel; a motor állapotüzenetei között nem frissül. */
export function filmPos(): number {
  const m = usePlayerStore.getState().media;
  return m.playing ? m.position + Math.max(0, Date.now() - m.positionAtMs) / 1000 : m.position;
}

/** A film A–B ismétlését az ablak végzi, ezért ott az ő jelzése is kell; zenénél a motoré elég. */
export const loopFits = (caps: readonly string[], engine: VideoStateMessage | null): boolean =>
  caps.includes("loop") && (!isFilm(engine) || engine!.features?.includes("loop") === true);
const isFilm = (e: VideoStateMessage | null) => e !== null && e.status !== "idle" && e.status !== "error";

/** Legalább ennyi az ismételt részlet (s) */
export const LOOP_MIN = 1;
/** Részlet ismétlése: először a kezdete, másodszor a vége, harmadszor abbahagyja. */
export function stepLoop(): void {
  if (!loopFits(useDspStore.getState().caps, useVideoStore.getState().engine)) return;
  const loop = useSystemStore.getState().lastStatus?.loop;
  const pos = Math.round(filmPos() * 10) / 10;
  if (loop && loop.b !== undefined) sendEngineMessage({ type: "loop_set", a: -1 });
  else if (loop && pos >= loop.a + LOOP_MIN) sendEngineMessage({ type: "loop_set", a: loop.a, b: pos });
  else sendEngineMessage({ type: "loop_set", a: pos });   // a kezdet elé tekerve ez lesz az új kezdet
}
const COMPARE_START = 0.4;
/** A vonal csak a megállt filmen él: ha megállt, az ablak elkészíti a két képet; ha máshonnan elindították vagy vége, eltűnik. */
function followCompare(st: VideoStateMessage): void {
  const { compare, hereToken } = useVideoStore.getState();
  if (!compare) return;
  const waiting = compare.state === "wait";
  const over = st.token !== hereToken || ["ended", "error", "idle"].includes(st.status);
  if (!over && st.status === "paused") {
    if (!waiting) return;
    useVideoStore.setState({ compare: { ...compare, state: "ask" } });
    void nativeVideoCall({ op: "compare", on: true, x: compare.x });
    return;
  }
  // amíg a szünet meg nem jön, és átmeneti állapotban (pl. töltés) a kérés érvényben marad
  if (!over && (waiting || st.status !== "playing")) return;
  useVideoStore.setState({ compare: null });
  if (!waiting) void nativeVideoCall({ op: "compare", on: false });
}

/** Ennyit várunk a motor jelzésére; utána a kérés elmegy, és a motor mondja meg, mi a baj. */
export const READY_WAIT_MS = 10_000;

/** A lejátszókönyvtár beszerzése után az ablak újra bejelentkezik; a film csak akkor indul, ha a motor késznek jelzi. */
export function whenVideoReady(ask: () => void): void {
  if (useVideoStore.getState().engine?.ready) return ask();
  const go = () => {
    clearTimeout(timer);
    unsub();
    ask();
  };
  const timer = setTimeout(go, READY_WAIT_MS);
  const unsub = useVideoStore.subscribe((s) => s.engine?.ready && go());
}

/** Az utolsó megnyitási kérés, hogy a hiányzó csomag beszerzése után folytatható legyen. */
let lastAsk: (() => void) | null = null;
export const retryOpen = (): (() => void) | undefined => {
  const ask = lastAsk;
  return ask ? () => whenVideoReady(ask) : undefined;
};

const num = (v: unknown) => (typeof v === "number" && Number.isFinite(v) ? v : 0);

function takeLive(ev: Record<string, unknown>): void {
  if (ev.playing !== true) avSamples = [];   // indulás és tekerés után az első értékek még nem a beállt állapotot mutatják
  else avSamples = [...avSamples, num(ev.avsyncMs)].slice(-AV_SAMPLES);
  const before = useVideoStore.getState().live;
  if (ev.playing !== true) slowSamples = [];
  else slowSamples = [...slowSamples, { dropped: num(ev.dropped), ms: Math.abs(num(ev.avsyncMs)) }].slice(-SLOW_SAMPLES);
  const full = slowSamples.length === SLOW_SAMPLES;
  const bad = full && (slowSamples[SLOW_SAMPLES - 1]!.dropped - slowSamples[0]!.dropped >= SLOW_DROPS || slowSamples.every((x) => x.ms > SLOW_MS));
  const slow = bad || (before.slow && !full);   // szünet és tekerés után a következő teljes mérésig marad
  const sorted = [...avSamples].sort((a, b) => a - b);
  const avsyncMs = ev.playing !== true ? before.avsyncMs : avSamples.length < AV_SAMPLES ? null : (sorted[1]! + sorted[2]!) / 2;
  useVideoStore.setState({ live: { avsyncMs, dropped: num(ev.dropped), frame: num(ev.frame), wait: ev.wait === "audio" || ev.wait === "cache" ? ev.wait : "", slow } });
}

/** A natív rész eseményei; a session indításakor kötjük be. */
export function bindNativeVideo(): () => void {
  lastMini = "";
  const theme = new MutationObserver(syncMini);
  theme.observe(document.documentElement, { attributes: true, attributeFilter: ["data-theme"] });
  const offs = [
    () => theme.disconnect(),
    useAppStore.subscribe((s, was) => { if (s.lang !== was.lang) syncMini(); }),
    usePlayerStore.subscribe((s, was) => { if (s.volumeMuted !== was.volumeMuted) syncMini(); }),
    onNativeVideoEvent(takeNative),
  ];
  return () => offs.forEach((off) => off());
}
function takeNative(ev: Record<string, unknown>): void {
    if (ev.event === "window") {
      windowFullscreen = ev.fullscreen === true;
      reportView();
      return;
    }
    if (ev.event === "subtitle") {
      if (ev.token === useVideoStore.getState().hereToken) useVideoStore.setState({ subtitle: typeof ev.text === "string" ? ev.text : "", subtitle2: typeof ev.text2 === "string" ? ev.text2 : "" });
      return;
    }
    const str = (v: unknown) => (typeof v === "string" ? v : "");
    switch (ev.event) {   // ezek csak a lapé
      case "preview":
        if (ev.token === useVideoStore.getState().hereToken) {
          useVideoStore.setState((s) => ({ previews: remember(s.previews, num(ev.t).toFixed(1), str(ev.src)) }));
        }
        return;
      case "poster":
        if (ev.src) {
          useVideoStore.setState((s) => ({ posters: remember(s.posters, str(ev.id), str(ev.src)) }));
          const { posters } = useVideoStore.getState();
          for (const id of askedPosters) if (!posters[id] && Object.keys(posters).length >= MAX_IMAGES) askedPosters.delete(id);   // a kiszorult kép újra kérhető
        }
        else askedPosters.delete(str(ev.id));   // később, a film megnyitása után már lehet
        posterDone(str(ev.id), Boolean(ev.src));
        return;
      case "shot":
        useVideoStore.setState({ shot: { src: str(ev.src), copied: false } });
        return;
      case "copied":
        useVideoStore.setState((s) => ({ shot: { ...s.shot, copied: ev.ok === true } }));
        return;
      case "audiofile":
        if (ev.ok !== true) useVideoStore.setState((s) => ({ toast: { kind: "audioFailed", id: (s.toast?.id ?? 0) + 1 }, shot: { src: "", copied: false } }));
        return;
      case "lines":
        if (typeof ev.done === "boolean" || ev.picture === true) {   // a teljes felirat darabja (askText); az igazításé `done` nélkül jön
          if (ev.token === useVideoStore.getState().hereToken) addText(ev);
          return;
        }
        if (ev.token === useVideoStore.getState().hereToken) {
          const list = (Array.isArray(ev.lines) ? ev.lines : []) as Array<{ t: number; text: string }>;
          useVideoStore.setState({ lines: { from: num(ev.from), to: num(ev.to), list } });
        }
        return;
      case "compare": {
        const { compare } = useVideoStore.getState();
        if (!compare || compare.state === "wait") return;
        if (ev.on === true) useVideoStore.setState({ compare: { ...compare, state: "on" } });
        else useVideoStore.getState().stopCompare();   // az ablak nem tudta elkészíteni, vagy maga zárta be
        return;
      }
      case "screen":
        useVideoStore.setState({ screen: { id: str(ev.id), name: str(ev.name), live: ev.live === true } });
        reportView();
        return;
      case "screens":
        useVideoStore.getState().onConnected();   // a motor is az új kijelzőlistát lássa
        return;
      case "screen_lost":
        useVideoStore.setState({ lostScreen: str(ev.name) || `#${num(ev.number)}` });
        useVideoStore.getState().set("screen", "");
        sendEngineMessage({ type: "media", action: "pause" });
        return;
      case "key":   // a kisablakban vagy a másik kijelző ablakában nyomták meg
        if (ev.key === "Escape") useVideoStore.getState().set("screen", "");
        else takeKey(ev);
        return;
      case "mini_button": {   // a kisablak gombja ugyanaz, mint a lejátszósávé
        const p = usePlayerStore.getState();
        if (ev.button === "sound" && p.volumeAvailable) p.toggleMute();
        else if (ev.button === "play") p.togglePlay();
        return;
      }
      case "package":
        useVideoPackageStore.getState().progress(ev);
        return;
      case "drag":
        useVideoStore.setState({ dragVideo: ev.video === true || ev.audio === true });
        return;
      case "drop":
        if (Array.isArray(ev.files)) { receiveFiles(ev as unknown as Opened); return; }
        // régebbi ablak: csak filmek, útvonalként
        useVideoStore.getState().openFiles((Array.isArray(ev.paths) ? ev.paths : []).filter((p): p is string => typeof p === "string"));
        return;
    }
    const mine = ev.token === useVideoStore.getState().hereToken;
    if (ev.event === "position" && mine) takeLive(ev);
    if (ev.event === "loaded" && mine) {
      useVideoStore.setState({ file: { container: typeof ev.container === "string" ? ev.container : "", bytes: num(ev.bytes), slowDecoder: ev.slowDecoder === true } });
    }
    if (ev.event === "snapshot" || ev.event === "subfile") {
      const kind: VideoToast | null =
        ev.event === "subfile" ? (ev.ok === true ? null : "subFileFailed") : ev.ok !== true ? "snapshotFailed" : ev.where === "home" ? "home" : "pictures";
      if (mine && kind) useVideoStore.setState((s) => ({ toast: { kind, id: (s.toast?.id ?? 0) + 1 }, shot: { src: "", copied: false } }));
      return;
    }
    if (ev.event === "stopped" || ev.event === "error") {
      if (ev.token === useVideoStore.getState().hereToken) useVideoStore.setState((s) => ({ hereToken: 0, stoppedToken: s.hereToken, subtitle: "", subtitle2: "", text: null }));
    }
    // a natív rész eseménye változatlanul megy tovább (a mezőit a motor ellenőrzi)
    if (typeof ev.token === "number") sendEngineMessage({ ...ev, type: "video_event" } as unknown as ClientMessage);
    if (ev.event === "loaded") reportView();
}

/** Látszik-e a videó a Most szól nézetben: megy, vagy hibával állt meg, és közben más nem szól. */
export function videoVisible(engine: VideoStateMessage | null, mediaAvailable: boolean): boolean {
  if (!engine) return false;
  if (engine.status !== "idle") return true;
  return Boolean(engine.error) && !mediaAvailable;
}

export function tracksOf(engine: VideoStateMessage | null, kind: VideoTrack["kind"]): VideoTrack[] {
  return (engine?.tracks ?? []).filter((t) => t.kind === kind);
}

/** Szól-e a film hangja: van kiválasztott, lejátszható hangsáv. */
export function hasSound(engine: VideoStateMessage | null): boolean {
  return (engine?.aid ?? 0) > 0;
}

/** A hangsáv csatornái a szokásos írásmóddal: 6 -> „5.1” */
export function channelsName(n: number | undefined): string {
  if (!n) return "";
  return n === 6 ? "5.1" : n === 8 ? "7.1" : n === 7 ? "6.1" : `${n}.0`;
}

const CODEC_NAMES: Record<string, string> = {
  h264: "H.264", hevc: "H.265", av1: "AV1", vp9: "VP9", vp8: "VP8", vvc: "H.266", mpeg2video: "MPEG-2", mpeg4: "MPEG-4",
  aac: "AAC", ac3: "AC-3", eac3: "E-AC-3", dts: "DTS", truehd: "TrueHD", opus: "Opus", flac: "FLAC",
};
export function codecName(codec: string | undefined): string {
  if (!codec) return "";
  return CODEC_NAMES[codec] ?? codec.toUpperCase();
}
