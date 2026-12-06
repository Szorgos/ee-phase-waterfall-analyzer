import { Disc3, Pause, Play, SkipBack, SkipForward, Volume2, VolumeX } from "lucide-react";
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
 * Fix alsó lejátszósáv váz (DESIGN.md 2. pont, 64px).
 * A teljes lejátszóvezérlés a 4. fázisban épül ki.
 */
export function PlayerBar() {
  const lang = useAppStore((s) => s.lang);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const player = useAppStore((s) => s.player);

  const t = (key: string) => translate(lang, key);
  const hasTrack = Boolean(player.title);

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
            {hasTrack ? player.artist || player.album : "Aqulify"}
          </div>
        </div>
      </div>

      <div className="flex items-center gap-2">
        <button
          type="button"
          className="aq-btn"
          disabled={!connected || !hasTrack}
          onClick={() => sendEngineMessage({ type: "player_cmd", cmd: "prev" })}
          aria-label={t("np.prev")}
          title={t("np.prev")}
        >
          <SkipBack size={14} aria-hidden="true" />
        </button>

        <button
          type="button"
          className="aq-btn aq-btn-primary"
          disabled={!connected || !hasTrack}
          onClick={() =>
            sendEngineMessage({ type: "player_cmd", cmd: player.playing ? "pause" : "play" })
          }
          aria-label={player.playing ? t("np.pause") : t("np.play")}
          title={player.playing ? t("np.pause") : t("np.play")}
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
          disabled={!connected || !hasTrack}
          onClick={() => sendEngineMessage({ type: "player_cmd", cmd: "next" })}
          aria-label={t("np.next")}
          title={t("np.next")}
        >
          <SkipForward size={14} aria-hidden="true" />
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
