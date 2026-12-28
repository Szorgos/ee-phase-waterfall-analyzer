import { create } from "zustand";
import {
  installVideoPackage, pickVideoPackage, type VideoPackageInfo, videoPackageInfo, type VideoPackageResult,
} from "@/ws/videoPackage";

/** „Csomag a videóhoz”: a külső lejátszókönyvtár beszerzése és ellenőrzése. */
interface VideoPackageState {
  /** null: ez az ablak nem kínál csomagot, a lap nem jelenik meg */
  info: VideoPackageInfo | null;
  open: boolean;
  /** `pick`: nyitva a fájlválasztó; `check`: az ellenőrzés fut */
  busy: "pick" | "check" | null;
  picked: string;
  result: VideoPackageResult | null;
  /** A film újraindítása siker után; null: nincs mit folytatni */
  resume: (() => void) | null;
  refresh: () => Promise<void>;
  show: (resume?: () => void) => void;
  close: () => void;
  pick: () => Promise<void>;
}

export const useVideoPackageStore = create<VideoPackageState>((set, get) => ({
  info: null,
  open: false,
  busy: null,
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
}));
