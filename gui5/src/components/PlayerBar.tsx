import { Disc3, Pause, Play, SkipBack, SkipForward, Square, Volume2, VolumeX } from "lucide-react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { sendEngineMessage } from "@/ws/session";

function formatTime(sec: number): string {
  if (!Number.isFinite(sec) || sec <= 0) return "0:00";
  const total = Math.floor(sec);
  const m = Math.floor(total / 60);
  const s = total % 60;
  return `${m}:${s < 10 ? "0" : ""}${s}`;
}

/**
 * Fix alsó lejátszósáv (DESIGN.md 2. pont, 64px).
 * A valódi `media` WS-protokollt használja (gui_player.js L859–904).
 * A sor, tekerő, hangerőcsúszka és borító a 3b szeletben bővül; hatástalan gomb nincs.
 */
export function PlayerBar() {
  const lang = useAppStore((s) => s.lang);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const player = useAppStore((s) => s.player);

  const t = (key: string) => translate(lang, key);
  const hasMedia = connected && player.available;
  const hasTrack = player.available && Boolean(player.title);
  const isExternal = Boolean(player.app) && player.app !== "Aqulify";

  const canTogglePlay =
    hasMedia && (isExternal ? player.canPlay || player.canPause : player.playing ? player.canPause : player.canPlay);
  const canPrev = hasMedia && player.canPrev;
  const canNext = hasMedia && player.canNext;

  const handleTogglePlay = () => {
    if (!canTogglePlay) return;
    const action = isExternal ? "toggle" : player.playing ? "pause" : "play";
    sendEngineMessage({ type: "media", action });
  };

  return (
    <>
      <div className="flex items-center gap-3 min-w-0 flex-1 max-w-[340px]">
        <div
          className="flex items-center justify-center w-10 h-10 rounded-sm border border-border bg-surface-2 text-ink-muted shrink-0"
          aria-hidden="true"
        >
          <Disc3 size={18} />
        </div>
        <div className="min-w-0">
          <div className="text-[13px] font-medium text-ink truncate">
            {hasTrack ? player.title : t("np.nothing")}
          </div>
          <div className="text-[11px] text-ink-muted truncate">
            {hasTrack ? player.artist || player.album || player.app : "Aqulify"}
          </div>
        </div>
      </div>

      <div className="flex items-center gap-2">
        <button
          type="button"
          className="aq-btn"
          disabled={!canPrev}
          onClick={() => sendEngineMessage({ type: "media", action: "previous" })}
          aria-label={t("np.prev")}
          title={t("np.prev")}
          data-testid="player-prev"
        >
          <SkipBack size={14} aria-hidden="true" />
        </button>

        <button
          type="button"
          className="aq-btn aq-btn-primary"
          disabled={!canTogglePlay}
          onClick={handleTogglePlay}
          aria-label={player.playing ? t("np.pause") : t("np.play")}
          title={player.playing ? t("np.pause") : t("np.play")}
          data-testid="player-play"
        >
          {player.playing ? (
            <Pause size={14} aria-hidden="true" />
          ) : (
            <Play size={14} aria-hidden="true" />
          )}
        </button>

        <button
          type="button"
          className="aq-btn"
          disabled={!canNext}
          onClick={() => sendEngineMessage({ type: "media", action: "next" })}
          aria-label={t("np.next")}
          title={t("np.next")}
          data-testid="player-next"
        >
          <SkipForward size={14} aria-hidden="true" />
        </button>

        <button
          type="button"
          className="aq-btn"
          disabled={!hasMedia}
          onClick={() => sendEngineMessage({ type: "media", action: "stop" })}
          aria-label={t("np.stop")}
          title={t("np.stop")}
          data-testid="player-stop"
        >
          <Square size={12} aria-hidden="true" />
        </button>

        <span className="ms-2 font-mono text-[11px] text-ink-muted tabular-nums">
          {formatTime(player.position)} / {formatTime(player.duration)}
        </span>
      </div>

      <div className="flex items-center justify-end gap-2 min-w-[120px] flex-1 max-w-[220px]">
        {player.muted ? (
          <VolumeX size={15} className="text-ink-muted shrink-0" aria-hidden="true" />
        ) : (
          <Volume2 size={15} className="text-ink-muted shrink-0" aria-hidden="true" />
        )}
        <span className="font-mono text-[11px] text-ink-muted tabular-nums">
          {Math.round(player.volume)}%
        </span>
      </div>
    </>
  );
}
