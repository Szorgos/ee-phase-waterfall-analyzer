import { create } from "zustand";
import {
  cancelVideoPackageDownload, downloadVideoPackage, installVideoPackage, pickVideoPackage, searchVideoPackage, type VideoPackageInfo, videoPackageInfo, type VideoPackageResult,
} from "@/ws/videoPackage";

const LATER = "aqulify_vpk_later";

/** „Csomag a videóhoz”: a külső lejátszókönyvtár beszerzése és ellenőrzése. */
interface VideoPackageState {
  /** null: ez az ablak nem kínál csomagot, a lap nem jelenik meg */
  info: VideoPackageInfo | null;
  open: boolean;
  /** `pick`: nyitva a fájlválasztó; `check`: az ellenőrzés fut; `download`: a letöltés vagy a telepítés megy; `search`: a könyvtár keresése (Mac) */
  busy: "pick" | "check" | "download" | "search" | null;
  /** A letöltött bájtok; az összes az `info.bytes` */
  got: number;
  /** Macen: az éppen települő csomag neve, és mikor indult a telepítés */
  item: string;
  since: number;
  /** Macen az első indítás sávja: a „Később” után nem jön vissza */
  later: boolean;
  picked: string;
  result: VideoPackageResult | null;
  /** A film újraindítása siker után; null: nincs mit folytatni */
  resume: (() => void) | null;
  refresh: () => Promise<void>;
  show: (resume?: () => void) => void;
  close: () => void;
  pick: () => Promise<void>;
  download: () => Promise<void>;
  search: () => Promise<void>;
  postpone: () => void;
  /** A letöltés megszakítása; ha épp nem tölt, nem tesz semmit */
  stop: () => void;
  /** A natív rész „package” eseménye */
  progress: (ev: Record<string, unknown>) => void;
}

function readLater(): boolean {
  try { return localStorage.getItem(LATER) === "1"; } catch { return false; }
}

export const useVideoPackageStore = create<VideoPackageState>((set, get) => ({
  info: null,
  open: false,
  busy: null,
  got: 0,
  item: "",
  since: 0,
  later: readLater(),
  picked: "",
  result: null,
  resume: null,
  refresh: async () => {
    const info = await videoPackageInfo();
    set({ info });
  },
  show: (resume) => {
    const { info, busy } = get();
    if (!info) return;
    // a bezárt lap mögött még futó ellenőrzés eredménye az újra megnyitott lapon látszik
    set({ open: true, resume: resume ?? null, ...(busy ? {} : { picked: "", result: info.state === "ready" ? "ok" : null }) });
  },
  close: () => set({ open: false }),
  pick: async () => {
    if (get().busy) return;
    set({ busy: "pick" });
    const name = await pickVideoPackage();
    // megszakítva: minden marad, ahogy volt
    if (!name) return set({ busy: null });
    set({ busy: "check", picked: name, result: null });
    const result = await installVideoPackage();
    set({ busy: null, result });
    if (result === "ok") await get().refresh();
  },
  download: async () => {
    if (get().busy) return;
    set({ busy: "download", got: 0, item: "", since: Date.now(), picked: "", result: null });
    const mac = get().info?.mac;
    const result = await downloadVideoPackage(mac ? "install_failed" : "offline");
    if (mac) await get().refresh();   // előbb: a hely, a változat vagy a hiba oka az eredménnyel együtt látszódjon
    // megszakítva: vissza a választáshoz, hibaüzenet nélkül
    set({ busy: null, result: result === "cancelled" ? null : result });
    if (result === "ok" && !mac) await get().refresh();
  },
  search: async () => {
    if (get().busy) return;
    set({ busy: "search", picked: "" });
    const result = await searchVideoPackage();
    await get().refresh();
    set({ busy: null, result });
  },
  postpone: () => {
    set({ later: true, open: false });
    try { localStorage.setItem(LATER, "1"); } catch { /* tiltott tároló: a mostani indításra ez is elég */ }
  },
  stop: () => {
    if (get().busy === "download") cancelVideoPackageDownload();
  },
  progress: (ev) => {
    if (get().busy !== "download") return;
    if (ev.checking === true) set({ busy: "check" });
    else if (typeof ev.got === "number") set({ got: ev.got });
    else if (typeof ev.item === "string") set({ item: ev.item });
  },
}));
