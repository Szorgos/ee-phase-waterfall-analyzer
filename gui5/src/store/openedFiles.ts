/**
 * „Megnyitás ezzel”: a fájlkezelőből kapott fájlokat az ablak ellenőrzi és tárolja, a lap akkor veszi át, amikor a motorral
 * már összekapcsolódott (`aqTakeOpenFiles`). Később érkezőnél az ablak szól (`aqOpenPending`). Új motorüzenet nincs: a film a
 * sorba kerül, a zene a meglévő fájlmegnyitáson megy. Az ablakra húzott fájlok ugyanide jönnek, ugyanebben az alakban.
 */
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { useVideoStore, whenVideoReady } from "@/store/videoStore";
import { sendEngineMessage } from "@/ws/session";
import { videoPackageInfo } from "@/ws/videoPackage";

export interface Opened {
  files: Array<{ path: string; kind: "video" | "music" }>;
  /** Az előző átvételhez tartozik (több kijelölt fájl): a sor végére */
  add: boolean;
  /** Fájllal indították, de egyiket sem lehet megnyitni */
  refused: boolean;
}

/** Ennyit várunk, hogy az ablak bejelentkezzen a motornál; utána a kérés elmegy, és a motor mondja meg, mi a baj. */
const HOST_WAIT_MS = 10_000;

function toast(key: string): void {
  useSystemStore.getState().showToast(translate(useAppStore.getState().lang, key), "error", 8000);
}

function whenWindowHosts(go: () => void): void {
  if (useVideoStore.getState().engine?.host) return go();
  const done = () => {
    clearTimeout(timer);
    unsub();
    go();
  };
  const timer = setTimeout(done, HOST_WAIT_MS);
  const unsub = useVideoStore.subscribe((s) => s.engine?.host && done());
}

/** Az indulásra váró filmek; ami közben érkezik ugyanahhoz a kijelöléshez, ide kerül, hogy a sorrend megmaradjon. */
let waiting: string[] | null = null;

function openVideos(paths: string[]): void {
  waiting = paths;
  const open = () => {
    if (waiting !== paths) return;   // közben mást kértek
    waiting = null;
    useVideoStore.getState().openFiles(paths);
  };
  whenWindowHosts(() => {
    void videoPackageInfo().then((info) => {
      // hiányzó csomagnál nincs mire várni: a kérés hibája mutatja a csomaglapot, onnan a film folytatható
      if (info && info.state !== "ready") open();
      else whenVideoReady(open);
    });
  });
}

export async function takeOpenedFiles(): Promise<void> {
  const take = typeof window === "undefined" ? undefined : window.aqTakeOpenFiles;
  if (typeof take !== "function" || useAppStore.getState().connectionPhase !== "connected") return;   // kapcsolódáskor újra sor kerül rá
  let got: Opened | null = null;
  try {
    got = (await take()) as Opened | null;
  } catch {
    return;
  }
  if (got && Array.isArray(got.files)) receiveFiles(got);
}

/** A kapott fájlok megnyitása: a fájlkezelőből és az ablakra húzva is ez az egy út van. */
export function receiveFiles(got: Opened): void {
  if (got.refused) toast("open.refused");
  const first = got.files[0];
  if (!first) return;
  if (useAppStore.getState().activeTargetId !== "local") return toast("open.otherMachine");   // a fájl ezen a gépen van
  if (first.kind === "video") {
    const paths = got.files.filter((f) => f.kind === "video").map((f) => f.path);
    if (got.add && waiting) waiting.push(...paths);
    else if (got.add) sendEngineMessage({ type: "queue_add", next: false, source: "files", paths });
    else openVideos(paths);
  } else if (!got.add) {
    waiting = null;
    // a sorba csak a zenetár száma fér be: több zenéből az első szól
    sendEngineMessage({ type: "player_open", path: first.path });
  }
}

if (typeof window !== "undefined") window.aqOpenPending = () => void takeOpenedFiles();
