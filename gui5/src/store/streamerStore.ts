/**
 * A lejátszás célja: ez a gép vagy egy hálózati lejátszó (`streamer_select` / `streamer_target`, ws-protokoll.md 5.).
 * A tárolóban mindig a motor utolsó jelentése áll; a hangerő és a némítás helyi (még nem nyugtázott) értéke csak
 * rövid ideig látszik, utána újra a motoré.
 */
import { create } from "zustand";
import { translate, type LangCode } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";
import type { ServerMessage, StreamerTargetMessage } from "@/ws/protocol";
import { sendEngineMessage } from "@/ws/session";

/** Ennyi ideig látszik a felhasználó hangerő- / némítás-értéke, mielőtt a motoré érvényesül. */
export const STREAMER_HOLD_MS = 1500;

export interface StreamerTarget {
  /** "" = ez a gép */
  id: string;
  name: string;
  status: string;
  error: string;
  /** 0..1; null: a lejátszó nem közli */
  volume: number | null;
  /** null: ismeretlen (nincs némítás gomb) */
  muted: boolean | null;
  fixedVolume: boolean;
  /** Az utolsó átugrott szám sorszáma (0: nem volt); ha nő, szólunk */
  skipSeq: number;
}

export interface StreamerState {
  /** null: a motor (még) nem küldött `streamer_target`-et (régi motor vagy másik gép vezérlése) */
  target: StreamerTarget | null;
  volumeHold: number | null;
  muteHold: boolean | null;

  ingestServerMessage: (msg: ServerMessage) => void;
  reset: () => void;
  /** Lejátszó választása; `""` = ez a gép. A hibás, már kiválasztott lejátszóra: újrapróbálás. */
  select: (id: string) => void;
  retry: () => void;
  setVolume: (level01: number) => void;
  toggleMute: () => void;
}

let volumeTimer: ReturnType<typeof setTimeout> | undefined;
let muteTimer: ReturnType<typeof setTimeout> | undefined;

/** Igaz, ha a lejátszás célja hálózati lejátszó. */
export function isStreaming(target: StreamerTarget | null): target is StreamerTarget {
  return Boolean(target && target.id);
}

const KNOWN_ERRORS = [
  "format",
  "resource",
  "transition",
  "action",
  "file",
  "cue",
  "no_fetch",
  "unreachable",
  "not_found",
  "not_renderer",
  "no_route",
  "port_busy",
  "server",
];

/** A hibakód feliratának kulcsa (ismeretlen kód, `renderer`, `instance`: általános szöveg). */
export function streamerErrorKey(code: string): string {
  return KNOWN_ERRORS.includes(code) ? `streamer.err.${code}` : "streamer.err.renderer";
}

/** Az állapot felirata. `hasTrack`: van betöltött szám (a `connecting` ekkor a lejátszóra várást jelenti). */
export function streamerStatusKey(target: StreamerTarget, hasTrack: boolean): string {
  switch (target.status) {
    case "connecting":
      return hasTrack ? "streamer.stWaiting" : "streamer.stConnecting";
    case "playing":
      return "streamer.stPlaying";
    case "paused":
      return "streamer.stPaused";
    case "stopped":
      return "streamer.stStopped";
    case "taken":
      return "streamer.stTaken";
    case "error":
      return streamerErrorKey(target.error);
    default:
      return "streamer.stSelected";
  }
}

function fromMessage(m: StreamerTargetMessage): StreamerTarget {
  return {
    id: typeof m.id === "string" ? m.id : "",
    name: typeof m.name === "string" ? m.name : "",
    status: typeof m.status === "string" ? m.status : "idle",
    error: typeof m.error === "string" ? m.error : "",
    volume: typeof m.volume === "number" && Number.isFinite(m.volume) ? Math.max(0, Math.min(1, m.volume)) : null,
    muted: typeof m.muted === "boolean" ? m.muted : null,
    fixedVolume: Boolean(m.fixedVolume),
    skipSeq: typeof m.skipped?.seq === "number" && Number.isFinite(m.skipped.seq) ? m.skipped.seq : 0,
  };
}

/** Az átugrott szám értesítése: melyik maradt ki, és miért. Több egymás utáninál az utolsót nevezi meg. */
function skippedText(lang: LangCode, s: NonNullable<StreamerTargetMessage["skipped"]>): string {
  const reason = translate(lang, streamerErrorKey(typeof s.reason === "string" ? s.reason : ""));
  const title = typeof s.title === "string" ? s.title : "";
  if (!title) return reason;
  const n = typeof s.count === "number" ? s.count : 1;
  // a "$" a replaceAll cserében különleges jel: a címben szó szerint kell
  return translate(lang, n > 1 ? "streamer.skippedMany" : "streamer.skipped", { n, reason, title: title.replaceAll("$", "$$$$") });
}

export const useStreamerStore = create<StreamerState>((set, get) => ({
  target: null,
  volumeHold: null,
  muteHold: null,

  ingestServerMessage: (msg) => {
    if (msg.type !== "streamer_target") return;
    const prev = get().target;
    const next = fromMessage(msg as StreamerTargetMessage);
    set({ target: next });
    // Az átugrott számot megnevezzük. Az első üzenet régi átugrást is hozhat (pl. az oldal újratöltése után): arról nem.
    const skipped = (msg as StreamerTargetMessage).skipped;
    if (prev && next.id && skipped && next.skipSeq > prev.skipSeq) {
      const lang = useAppStore.getState().lang;
      useSystemStore.getState().showToast(skippedText(lang, skipped), "warn", 6000, undefined, "streamer-skipped");
    }
    // Ha nincs mire továbblépni, a formátumhiba a sávon marad; erről is szólunk.
    if (next.id && next.status === "error" && next.error === "format" && !(prev?.status === "error" && prev.error === "format")) {
      const lang = useAppStore.getState().lang;
      useSystemStore.getState().showToast(translate(lang, "streamer.err.format"), "info", 4000);
    }
  },

  reset: () => {
    clearTimeout(volumeTimer);
    clearTimeout(muteTimer);
    set({ target: null, volumeHold: null, muteHold: null });
  },

  select: (id) => {
    const target = get().target;
    if (target && target.id === id) {
      if (id && target.status === "error") get().retry();
      return;
    }
    // A rádió mindig ezen a gépen szól: lejátszó választásakor leáll, hogy ne szóljon két helyen.
    const radio = usePlayerStore.getState().radioStatus.state;
    if (id && radio && radio !== "idle") usePlayerStore.getState().stopRadio();
    clearTimeout(volumeTimer);
    clearTimeout(muteTimer);
    set({ volumeHold: null, muteHold: null });
    sendEngineMessage({ type: "streamer_select", id, mode: "file" });
  },

  retry: () => {
    const target = get().target;
    if (!isStreaming(target)) return;
    const player = usePlayerStore.getState();
    // Betöltött számnál a számot indítjuk újra; különben a lejátszóhoz kapcsolódunk újra.
    if (player.media.available && player.queueIndex >= 0) player.queueJump(player.queueIndex);
    else sendEngineMessage({ type: "streamer_select", id: target.id, mode: "file" });
  },

  setVolume: (level01) => {
    const target = get().target;
    if (!isStreaming(target) || target.fixedVolume || target.volume === null) return;
    const level = Math.max(0, Math.min(1, Number(level01.toFixed(3))));
    const unmute = (get().muteHold ?? target.muted) === true && level > 0;
    sendEngineMessage({ type: "set_volume", level, ...(unmute ? { muted: false } : {}) });
    clearTimeout(volumeTimer);
    set({ volumeHold: level, ...(unmute ? { muteHold: false } : {}) });
    volumeTimer = setTimeout(() => set({ volumeHold: null }), STREAMER_HOLD_MS);
    if (unmute) {
      clearTimeout(muteTimer);
      muteTimer = setTimeout(() => set({ muteHold: null }), STREAMER_HOLD_MS);
    }
  },

  toggleMute: () => {
    const target = get().target;
    if (!isStreaming(target) || target.muted === null) return;
    const muted = !(get().muteHold ?? target.muted);
    sendEngineMessage({ type: "set_volume", muted });
    clearTimeout(muteTimer);
    set({ muteHold: muted });
    muteTimer = setTimeout(() => set({ muteHold: null }), STREAMER_HOLD_MS);
  },
}));
