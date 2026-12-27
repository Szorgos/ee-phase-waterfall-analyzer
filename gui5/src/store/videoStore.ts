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
import { nativeVideoCall, onNativeVideoEvent, setWindowFullscreen } from "@/ws/nativeBridge";
import type { ClientMessage, ServerMessage, VideoStateMessage, VideoTrack } from "@/ws/protocol";
import { sendEngineMessage } from "@/ws/session";

export interface VideoState {
  /** null: a motor nem tud videót (más rendszer, régi motor), vagy még nem jelentkezett */
  engine: VideoStateMessage | null;
  /** Az ebben az ablakban futó tétel jele (0: nincs) */
  hereToken: number;
  /** A lap által rajzolt feliratszöveg (a formázott és a képes feliratot a natív rész rajzolja) */
  subtitle: string;
  /** Nyitva van-e a videó teljes képernyős rétege */
  fullscreen: boolean;
  /** Az utolsó `queue_result` hibája egy megnyitási kísérletnél ("" = nincs) */
  openError: string;

  ingestServerMessage: (msg: ServerMessage) => void;
  /** Kapcsolat a motorral: bejelentkezés gazdaként; megszakadáskor a motor állapota ismeretlen */
  onConnected: () => void;
  onDisconnected: () => void;
  setFullscreen: (on: boolean) => void;
  setSubtitleTrack: (id: number) => void;
  openFiles: (paths: string[]) => void;
}

/** Az ablak tényleges teljes képernyős állapota (a natív rész jelzi). */
let windowFullscreen = false;
let lastView = "";

function reportView(): void {
  const { hereToken, fullscreen } = useVideoStore.getState();
  if (!hereToken) return;
  const on = fullscreen && windowFullscreen;
  const key = `${hereToken}|${on}`;
  if (key === lastView) return;
  lastView = key;
  sendEngineMessage({ type: "video_event", token: hereToken, event: "view", fullscreen: on, screen: "" });
}

export const useVideoStore = create<VideoState>((set, get) => ({
  engine: null,
  hereToken: 0,
  subtitle: "",
  fullscreen: false,
  openError: "",

  ingestServerMessage: (msg) => {
    switch (msg.type) {
      case "video_state": {
        const st = msg as VideoStateMessage;
        set({ engine: st, ...(st.status !== "idle" ? { openError: "" } : {}) });
        if (st.status === "idle" && get().fullscreen) get().setFullscreen(false);
        return;
      }
      case "video_open": {
        const m = msg as { token?: number };
        if (typeof m.token !== "number") return;
        set({ hereToken: m.token, subtitle: "", openError: "" });
        lastView = "";
        void nativeVideoCall({ op: "open", ...(msg as unknown as Record<string, unknown>) });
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
        void nativeVideoCall({ op: "cmd", ...(msg as unknown as Record<string, unknown>) });
        return;
      }
      case "queue_result": {
        const m = msg as { ok?: boolean; error?: string };
        if (m.ok === false && ["not_video", "file", "no_host", "no_player", "no_video"].includes(m.error ?? "")) {
          set({ openError: m.error ?? "" });
        }
        return;
      }
    }
  },

  onConnected: () => {
    void nativeVideoCall({ op: "init" }).then((info) => {
      if (!info) return;   // böngésző vagy videó nélküli ablak
      const { hereToken } = get();
      sendEngineMessage({ type: "video_host", ...info, ...(hereToken ? { token: hereToken } : {}) });
    });
  },
  onDisconnected: () => set({ engine: null }),

  setFullscreen: (on) => {
    if (on === get().fullscreen || (on && !get().hereToken)) return;
    set({ fullscreen: on });
    if (!on) setWindowFullscreen(false);
    reportView();
  },

  setSubtitleTrack: (id) => sendEngineMessage({ type: "video_set", key: "sid", value: id }),

  openFiles: (paths) => {
    if (paths.length === 0) return;
    set({ openError: "" });
    sendEngineMessage({ type: "queue_play", source: "files", paths });
  },
}));

/** A natív rész eseményei; a session indításakor kötjük be. */
export function bindNativeVideo(): () => void {
  return onNativeVideoEvent((ev) => {
    if (ev.event === "window") {
      windowFullscreen = ev.fullscreen === true;
      reportView();
      return;
    }
    if (ev.event === "subtitle") {
      if (ev.token === useVideoStore.getState().hereToken) useVideoStore.setState({ subtitle: typeof ev.text === "string" ? ev.text : "" });
      return;
    }
    if (ev.event === "stopped" || ev.event === "error") {
      if (ev.token === useVideoStore.getState().hereToken) useVideoStore.setState({ hereToken: 0, subtitle: "" });
    }
    // a natív rész eseménye változatlanul megy tovább (a mezőit a motor ellenőrzi)
    if (typeof ev.token === "number") sendEngineMessage({ ...ev, type: "video_event" } as unknown as ClientMessage);
    if (ev.event === "loaded") reportView();
  });
}

/** Látszik-e a videó a Most szól nézetben: megy, vagy hibával állt meg, és közben más nem szól. */
export function videoVisible(engine: VideoStateMessage | null, mediaAvailable: boolean): boolean {
  if (!engine) return false;
  if (engine.status !== "idle") return true;
  return Boolean(engine.error) && !mediaAvailable;
}

export function subtitleTracks(engine: VideoStateMessage | null): VideoTrack[] {
  return (engine?.tracks ?? []).filter((t) => t.kind === "sub");
}

const CODEC_NAMES: Record<string, string> = {
  h264: "H.264", hevc: "H.265", av1: "AV1", vp9: "VP9", vp8: "VP8", vvc: "H.266", mpeg2video: "MPEG-2", mpeg4: "MPEG-4",
  aac: "AAC", ac3: "AC-3", eac3: "E-AC-3", dts: "DTS", truehd: "TrueHD", opus: "Opus", flac: "FLAC",
};
export function codecName(codec: string | undefined): string {
  if (!codec) return "";
  return CODEC_NAMES[codec] ?? codec.toUpperCase();
}
